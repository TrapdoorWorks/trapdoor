/* SPDX-License-Identifier: GPL-2.0-only
 *
 * For test/network.sh: a Wi-Fi adapter and what it hears, inside the QEMU build, as QEMU has neither. It stands in for
 * the USB driver's Wi-Fi calls (linked with --wrap): a model of the RTL8188EU's registers, some networks, and an access
 * point of one of them that does WPA2 for real and passes the frames on to QEMU's USB Ethernet adapter. The program
 * itself is told that there is no cable. The word at SWITCH, set from the serial port with mw, says what is out there.
 */
#include <string.h>
#include "ecm_h6.h"
#include "support.h"
#include "usb_h6.h"
#include "wifi_crypto_h6.h"
#include "wifi_h6.h"

#define SWITCH      0x4f000000UL
#define NO_ADAPTER  1               /* pulled out */
#define SILENT      2               /* the access point is switched off */
#define CABLE       4               /* the cable is in after all */
#define DEAD        8               /* the adapter answers no more */
#define TURN_AWAY   16              /* the access point ends the connection, once */

int __real_ecm_h6_present(void);
int __real_ecm_h6_link(void);
int __real_ecm_h6_send(const void *frame, uint32_t length);
int __real_ecm_h6_receive(void *buf, uint32_t max);

static const char ssid[] = "Home Net", passphrase[] = "correct horse 5";
static const uint8_t AP[6] = { 2, 0, 0, 0, 0, 0x0a }, STA[6] = { 0x74, 0xda, 0x38, 0x11, 0x22, 0x33 };

static uint8_t regs[0x10000], efuse[512];

/* what the adapter has received and not handed over */
#define AIR     64
static uint8_t air[AIR][2048], given[2048];
static int air_length[AIR];
static uint32_t put_at, take_at;

static uint8_t pmk[32], ptk[48], gtk[16], anonce[32];
static uint64_t number, group_number, replay;
static int stage;                   /* 0 nobody, 1 joined and without keys, 2 with */

static uint32_t out_there(void)
{
    return rd32le(SWITCH);
}

/* ---- the chip's registers, as in test/wifi_chip.c ---- */

static uint32_t pack(uint32_t at, uint32_t offset, const uint8_t *bytes)
{
    uint32_t section = offset / 8;

    if (section < 15) {
        efuse[at++] = (uint8_t)(section << 4);
    } else {
        efuse[at++] = (uint8_t)(((section & 7) << 5) | 0x0f);
        efuse[at++] = (uint8_t)((section >> 3) << 4);
    }
    memcpy(efuse + at, bytes, 8);
    return at + 8;
}

static void begin(void)
{
    static const uint8_t id[8] = { 0x29, 0x81, 0, 0, 0, 0, 0, 0 };
    static const uint8_t a[8] = { 9, 9, 9, 9, 9, 9, 9, 0x74 }, b[8] = { 0xda, 0x38, 0x11, 0x22, 0x33, 9, 9, 9 };
    static int begun;

    if (begun)
        return;
    begun = 1;
    memset(efuse, 0xff, sizeof efuse);
    uint32_t at = pack(0, 0, id);
    at = pack(at, 0xd0, a);
    pack(at, 0xd8, b);
    regs[0x06] = 2;
    h6_wpa_psk(passphrase, (const uint8_t *)ssid, sizeof ssid - 1, pmk);
}

int __wrap_usb_h6_wifi_present(void) { return !(out_there() & NO_ADAPTER); }

uint32_t __wrap_usb_h6_wifi_generation(void)
{
    static uint32_t n;
    static int was;
    int now = __wrap_usb_h6_wifi_present();

    if (now && !was)
        n++;
    was = now;
    return now ? n : 0;
}

int __wrap_usb_h6_wifi_chip(void) { return H6_WIFI_8188EU; }
int __wrap_usb_h6_wifi_out_pipes(void) { return 2; }

const char *__wrap_usb_h6_adapter(int which, int *supported)
{
    (void)which;
    *supported = 1;
    return 0;
}

int __wrap_usb_h6_wifi_reg(void *ctx, int write, uint16_t addr, void *buf, int len)
{
    (void)ctx;
    begin();
    if (out_there() & (NO_ADAPTER | DEAD))
        return -1;
    if (!write) {
        memcpy(buf, regs + addr, (size_t)len);
        return len;
    }
    if (addr >= 0x1000 && addr < 0x2000)
        return len;                                 /* firmware */
    memcpy(regs + addr, buf, (size_t)len);
    if (addr == 0x1e0)
        regs[0x1e3] &= 0x3f;
    regs[0x05] &= (uint8_t)~1;
    regs[0x601] = 0;
    regs[0x06] |= 2;
    if (addr == 0x33 && !(regs[0x33] & 0x80)) {
        regs[0x30] = efuse[regs[0x31] | (regs[0x32] & 3) << 8];
        regs[0x33] |= 0x80;
    }
    if (addr == 0x80 && len == 2 && !(regs[0x80] & 1))
        regs[0x80] |= 4;
    if (addr == 0x02 && (regs[0x03] & 4) && (regs[0x80] & 2))
        regs[0x80] |= 0x40;
    return len;
}

/* ---- what is on the air ---- */

/* an 802.11 frame, as the chip hands it over: 24 bytes about it, 32 of its signal, itself, and 4 of its check */
static void hear(const uint8_t *f, int n, int signal)
{
    if (put_at - take_at >= AIR || 24 + 32 + n + 4 > (int)sizeof air[0])
        return;
    uint8_t *d = air[put_at % AIR];
    memset(d, 0, 24 + 32);
    memcpy(d + 24 + 32, f, (size_t)n);
    d[0] = (uint8_t)(n + 4);
    d[1] = (uint8_t)((n + 4) >> 8);
    d[2] = 4;
    d[3] = 1 << 2;
    d[12] = 4;
    d[28] = (uint8_t)((signal + 110) << 1);
    air_length[put_at++ % AIR] = 24 + 32 + n + 4;
}

static void beacon(const char *name, int id, int channel, int security, int signal)
{
    uint8_t f[128] = { 0x80 };
    int n = 36, length = (int)strlen(name);

    memset(f + 4, 0xff, 6);
    f[10] = f[16] = 2;
    f[15] = f[21] = (uint8_t)id;
    f[34] = security ? 0x10 : 0;
    f[n++] = 0;
    f[n++] = (uint8_t)length;
    memcpy(f + n, name, (size_t)length);
    n += length;
    f[n++] = 3;
    f[n++] = 1;
    f[n++] = (uint8_t)channel;
    if (security >= H6_WIFI_WPA2) {
        static const uint8_t rsn[20] = { 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0, 0 };
        f[n++] = 48;
        f[n++] = 20;
        memcpy(f + n, rsn, 20);
        if (security == H6_WIFI_WPA3)
            f[n + 17] = 8;
        n += 20;
    }
    hear(f, n, signal);
}

static void beacons(void)
{
    if (!(out_there() & SILENT)) {
        beacon(ssid, 0x0a, 6, H6_WIFI_WPA2, -50);
        beacon(ssid, 0x0b, 11, H6_WIFI_WPA2, -80);          /* the same network, further away */
    }
    beacon("Cafe guest", 0x10, 1, H6_WIFI_OPEN, -60);
    beacon("", 0x11, 1, H6_WIFI_WPA2, -45);
    beacon("Neighbour_5", 0x12, 3, H6_WIFI_WPA3, -70);
    beacon("A name of thirty-two characters!", 0x13, 9, H6_WIFI_WPA2, -72);
    beacon("FRITZ!Box 7590", 0x14, 13, H6_WIFI_WPA2, -78);
    beacon("upstairs", 0x15, 13, H6_WIFI_WPA2, -85);
}

static void parts(const uint8_t *f, uint64_t n, uint8_t *nonce, uint8_t *aad)
{
    nonce[0] = 0;
    memcpy(nonce + 1, f + 10, 6);
    for (int i = 0; i < 6; i++)
        nonce[7 + i] = (uint8_t)(n >> (40 - 8 * i));
    aad[0] = f[0] & 0x8f;
    aad[1] = (uint8_t)((f[1] & 0xc7) | 0x40);
    memcpy(aad + 2, f + 4, 18);
    aad[20] = aad[21] = 0;
}

/* data from the access point: from is the sender's address, key 0 for not encrypted */
static void data(const uint8_t *to, const uint8_t *from, const uint8_t *type, const uint8_t *payload, int n,
                 const uint8_t *key, int id, uint64_t at)
{
    static uint8_t f[1700];
    static const uint8_t snap[6] = { 0xaa, 0xaa, 3, 0, 0, 0 };
    uint8_t nonce[13], aad[22], *b = f + 24, *p = b + (key ? 8 : 0);

    memset(f, 0, 24);
    f[0] = 0x08;
    f[1] = (uint8_t)(0x02 | (key ? 0x40 : 0));
    memcpy(f + 4, to, 6);
    memcpy(f + 10, AP, 6);
    memcpy(f + 16, from, 6);
    memcpy(p, snap, 6);
    memcpy(p + 6, type, 2);
    memcpy(p + 8, payload, (size_t)n);
    n += 8;
    if (key) {
        h6_aes_t aes;
        b[0] = (uint8_t)at, b[1] = (uint8_t)(at >> 8), b[2] = 0;
        b[3] = (uint8_t)(0x20 | id << 6);
        for (int i = 2; i < 6; i++)
            b[2 + i] = (uint8_t)(at >> (8 * i));
        parts(f, at, nonce, aad);
        h6_aes_key(&aes, key);
        h6_ccm_encrypt(&aes, nonce, aad, 22, p, (uint32_t)n, p);
        n += 16;
    }
    hear(f, 24 + n, -50);
}

static void wrap(const uint8_t *key, const uint8_t *in, int n, uint8_t *out)
{
    h6_aes_t aes;
    uint8_t a[8], b[16];

    h6_aes_key(&aes, key);
    memset(a, 0xa6, 8);
    memcpy(out + 8, in, (size_t)n);
    for (int j = 0; j < 6; j++)
        for (int i = 1; i <= n / 8; i++) {
            memcpy(b, a, 8);
            memcpy(b + 8, out + 8 * i, 8);
            h6_aes_encrypt(&aes, b, b);
            memcpy(a, b, 8);
            a[7] ^= (uint8_t)(n / 8 * j + i);
            memcpy(out + 8 * i, b + 8, 8);
        }
    memcpy(out, a, 8);
}

static void key_frame(uint16_t info, int with_key)
{
    static uint8_t e[256];
    static const uint8_t type[2] = { 0x88, 0x8e };
    uint8_t mic[20];
    int n = 99;

    memset(e, 0, sizeof e);
    e[0] = 2, e[1] = 3, e[4] = 2;
    e[5] = (uint8_t)(info >> 8), e[6] = (uint8_t)info;
    replay++;
    for (int i = 0; i < 8; i++)
        e[9 + i] = (uint8_t)(replay >> (56 - 8 * i));
    memcpy(e + 17, anonce, 32);
    if (with_key) {
        uint8_t plain[32] = { 0xdd, 22, 0x00, 0x0f, 0xac, 1, 1, 0 };
        memcpy(plain + 8, gtk, 16);
        plain[24] = 0xdd;
        wrap(ptk + 16, plain, 32, e + 99);
        e[98] = 40;
        n += 40;
    }
    e[3] = (uint8_t)(n - 4);
    if (info & 0x100) {
        h6_hmac_sha1(ptk, 16, e, (uint32_t)n, e, 0, mic);
        memcpy(e + 81, mic, 16);
    }
    data(STA, AP, type, e, n, 0, 0, 0);
}

static void manage(uint8_t type, const uint8_t *body, int n)
{
    uint8_t f[40] = { type };

    memcpy(f + 4, STA, 6);
    memcpy(f + 10, AP, 6);
    memcpy(f + 16, AP, 6);
    memcpy(f + 24, body, (size_t)n);
    hear(f, 24 + n, -50);
}

static void turn_away(uint8_t reason)
{
    uint8_t body[2] = { reason, 0 };

    manage(0xc0, body, 2);
    stage = 0;
}

/* the second and fourth of the handshake */
static void eapol(const uint8_t *e, int n)
{
    uint8_t d[76], mic[20], copy[256];
    int info = e[5] << 8 | e[6];

    if (n < 99 || n > (int)sizeof copy)
        return;
    if (info == 0x010a && stage == 1) {
        int a_first = memcmp(AP, STA, 6) < 0, n_first = memcmp(anonce, e + 17, 32) < 0;
        memcpy(d, a_first ? AP : STA, 6);
        memcpy(d + 6, a_first ? STA : AP, 6);
        memcpy(d + 12, n_first ? anonce : e + 17, 32);
        memcpy(d + 44, n_first ? e + 17 : anonce, 32);
        h6_wpa_prf(pmk, "Pairwise key expansion", d, 76, ptk, 48);
    }
    memcpy(copy, e, (size_t)n);
    memset(copy + 81, 0, 16);
    h6_hmac_sha1(ptk, 16, copy, (uint32_t)n, copy, 0, mic);
    if (memcmp(mic, e + 81, 16)) {
        kprintf("air: wrong password\n");
        turn_away(15);
    } else if (info == 0x010a) {
        key_frame(0x13ca, 1);
    } else if (info == 0x030a) {
        kprintf("air: a station has joined\n");
        number = 0;
        stage = 2;
    }
}

int __wrap_usb_h6_wifi_send(void *ctx, int pipe, const uint8_t *bytes, int length)
{
    static uint8_t plain[1700], ether[1600];
    const uint8_t *f = bytes + 32, *p = f + 24;
    int n = length - 32 - 24;

    (void)ctx;
    (void)pipe;
    if (out_there() & (NO_ADAPTER | DEAD))
        return -1;
    if (out_there() & SILENT || memcmp(f + 4, AP, 6))
        return 0;
    if (f[0] == 0xb0) {
        static const uint8_t yes[6] = { 0, 0, 2, 0, 0, 0 };
        stage = 0;
        manage(0xb0, yes, 6);
    } else if (f[0] == 0x00) {
        static const uint8_t yes[6] = { 0x31, 4, 0, 0, 1, 0xc0 };
        if (p[5] != sizeof ssid - 1 || memcmp(p + 6, ssid, sizeof ssid - 1))
            return 0;
        manage(0x10, yes, 6);
        for (int i = 0; i < 32; i++)
            anonce[i] = (uint8_t)(usb_h6_wifi_now(0) >> (i & 15));
        for (int i = 0; i < 16; i++)
            gtk[i] = (uint8_t)(anonce[i] * 7 + i);
        stage = 1;
        group_number = 0;
        key_frame(0x008a, 0);
    } else if (f[0] == 0x08 && !(f[1] & 0x40)) {
        if (p[6] == 0x88 && p[7] == 0x8e)
            eapol(p + 8, n - 8);
    } else if (f[0] == 0x08 && stage == 2) {
        uint8_t nonce[13], aad[22];
        uint64_t at = p[0] | (uint64_t)p[1] << 8;
        h6_aes_t aes;
        for (int i = 2; i < 6; i++)
            at |= (uint64_t)p[2 + i] << (8 * i);
        parts(f, at, nonce, aad);
        h6_aes_key(&aes, ptk + 32);
        n -= 16;
        if (h6_ccm_decrypt(&aes, nonce, aad, 22, p + 8, (uint32_t)n, plain)) {
            kprintf("air: a frame that cannot be decrypted\n");
            return 0;
        }
        memcpy(ether, f + 16, 6);
        memcpy(ether + 6, f + 10, 6);
        memcpy(ether + 12, plain + 6, (size_t)n - 6);
        if (__real_ecm_h6_send(ether, (uint32_t)n + 6)) {
            static int full;
            kprintf("air: send queue full %d, %d bytes\n", ++full, n + 6);
            return -1;
        }
    }
    return 0;
}

int __wrap_usb_h6_wifi_receive(void *ctx, const uint8_t **out, uint32_t timeout_us)
{
    static uint64_t last;
    static uint8_t ether[1600];
    static int turned;
    uint64_t end = usb_h6_wifi_now(ctx) + timeout_us;

    do {
        usb_h6_poll();
        if (out_there() & (NO_ADAPTER | DEAD))
            return 0;
        if (usb_h6_wifi_now(ctx) - last > 100000) {
            last = usb_h6_wifi_now(ctx);
            beacons();
        }
        if (!(out_there() & TURN_AWAY))
            turned = 0;
        else if (!turned && stage == 2)
            turned = 1, turn_away(3);
        int n;
        while (!(out_there() & (CABLE | SILENT)) && put_at - take_at < AIR - 12 &&
               (n = __real_ecm_h6_receive(ether, sizeof ether)) > 14)
            if (stage == 2 && ether[0] & 1)
                data(ether, ether + 6, ether + 12, ether + 14, n - 14, gtk, 1, ++group_number);
            else if (stage == 2 && !memcmp(ether, STA, 6))
                data(ether, ether + 6, ether + 12, ether + 14, n - 14, ptk + 32, 0, ++number);
    } while (put_at == take_at && usb_h6_wifi_now(ctx) < end);
    if (put_at == take_at)
        return 0;
    int length = air_length[take_at % AIR];
    memcpy(given, air[take_at++ % AIR], (size_t)length);
    *out = given;
    return length;
}

int __wrap_ecm_h6_present(void) { return out_there() & CABLE ? __real_ecm_h6_present() : 0; }
int __wrap_ecm_h6_link(void) { return out_there() & CABLE ? __real_ecm_h6_link() : 0; }
int __wrap_ecm_h6_receive(void *buf, uint32_t max)
{
    return out_there() & CABLE ? __real_ecm_h6_receive(buf, max) : 0;
}
int __wrap_ecm_h6_send(const void *frame, uint32_t length)
{
    return out_there() & CABLE ? __real_ecm_h6_send(frame, length) : -1;
}
