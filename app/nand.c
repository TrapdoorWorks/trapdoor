/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The NAND. The kit's build only reads: RESET (0xFF), READ ID (0x90) and READ (0x00 .. 0x30) are all that is ever sent.
 * With NAND_WRITE there is also ERASE (0x60 .. 0xD0), PROGRAM (0x80 .. 0x10) and STATUS (0x70), for restore.c.
 * The controller's sequence is that of trapdoor-linux's U-Boot command (boot/u-boot/new/cmd/thea_nand.c), reading whole
 * 2176-byte pages with the controller's ECC and randomizer off; descrambling and error correction are done in software
 * by common/nand/thea_nand.c.
 */
#include <string.h>
#include "nand.h"
#include "support.h"
#include "thea_mark.h"
#include "thea_nand.h"

#define PPB         64
#define BLOCK_RAW   (PPB * THEA_RAW176)
#define MAX_BLOCKS  0x40            /* one command: the menu stands still while it runs */

#define ARENA       0x4d000000UL    /* for thea_alloc(): ordinary memory nobody else uses */
#define ARENA_SIZE  0x1000000UL

void *thea_alloc(size_t n)
{
    static uintptr_t used;
    uintptr_t at = used;

    n = (n + 63) & ~63UL;
    if (n > ARENA_SIZE - used)
        return 0;
    used += n;
    return (void *)(ARENA + at);
}

#ifdef NAND_SCRATCH
/* a build for the first try on the real chip: this block and no other can be changed. It is blank in the machine's
 * backup, and its partner 3656 is bad, so the stock system has no use for it. */
#ifdef QEMU
#define SCRATCH     5
#else
#define SCRATCH     3657
#endif
#define MAY_CHANGE(block)   ((block) == SCRATCH)
#else
#define MAY_CHANGE(block)   1
#endif

#ifdef QEMU
/* no NAND there: the test loads blocks of a backup into memory and these stand for the chip's first blocks */
#define FAKE_CHIP   0x52000000UL
static int hw_init(void) { return 0; }
static int read_id(uint8_t id[8])
{
    for (int i = 0; i < 8; i++)
        id[i] = 0;
    return 0;
}
/* the test sets these: how many blocks the chip has (8 unless said), and one block, plus 1, whose programs go wrong */
#define FAKE_BLOCKS (*(volatile uint32_t *)0x51ff0000UL)
#define FAKE_FAILS  (*(volatile uint32_t *)0x51ff0004UL)
/* and how long a page past those takes to read, as a blank one, in microseconds (0: there is none): a whole chip to look
 * through, for test/early.sh */
#define FAKE_SLOW   (*(volatile uint32_t *)0x51ff0008UL)
static uint32_t fake_blocks(void) { return FAKE_BLOCKS ? FAKE_BLOCKS : 8; }
#if defined(NAND_WRITE) || defined(NAND_SCRATCH)
static uint8_t *fake_page(uint32_t row) { return (uint8_t *)(FAKE_CHIP + (uintptr_t)row * THEA_RAW176); }
int nand_erase(uint32_t block)
{
    if (block >= fake_blocks() || !MAY_CHANGE(block))
        return -1;
    memset(fake_page(block * PPB), 0xff, BLOCK_RAW);
    return 0;
}
int nand_program(uint32_t row, const uint8_t *raw)
{
    if (row >= fake_blocks() * PPB || !MAY_CHANGE(row / PPB))
        return -1;
    for (int i = 0; i < (int)THEA_RAW176; i++)        /* programming only turns ones into zeros */
        fake_page(row)[i] &= raw[i];
    if (FAKE_FAILS == row / PPB + 1)
        for (int i = 0; i < 64; i++)
            fake_page(row)[i] = 0;
    return 0;
}
#endif
static int read_page(uint32_t row, uint8_t *out)
{
    if (row >= fake_blocks() * PPB && FAKE_SLOW) {
        uint64_t start, now, hz;
        __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(start), "=r"(hz));
        do
            __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(now));
        while ((now - start) * 1000000 / hz < FAKE_SLOW);
        memset(out, 0xff, THEA_RAW176);
        return 0;
    }
    if (row >= fake_blocks() * PPB)
        return -1;
    memcpy(out, (const void *)(FAKE_CHIP + (uintptr_t)row * THEA_RAW176), THEA_RAW176);
    return 0;
}
#else
#define CCU         0x03001000UL
#define PIO         0x0300b000UL
#define NFC         0x04011000UL

#define NFC_CTL     0x00
#define NFC_ST      0x04
#define NFC_ADDR_LO 0x14
#define NFC_ADDR_HI 0x18
#define NFC_CNT     0x20
#define NFC_CMD     0x24
#define NFC_ECC_CTL 0x34
#define NFC_RAM0    0x400

#define CTL_EN          (1u << 0)
#define CTL_RESET       (1u << 1)
#define ST_CMD_INT      (1u << 1)
#define ST_FIFO_FULL    (1u << 3)
#define CMD_ADR_NUM(n)  (((uint32_t)(n) - 1) << 16)
#define CMD_SEND_ADR    (1u << 19)
#define CMD_DATA_TRANS  (1u << 21)
#define CMD_SEND_CMD1   (1u << 22)
#define CMD_WAIT_FLAG   (1u << 23)

static uint32_t nrd(uint32_t o) { return rd32le(NFC + o); }
static void nwr(uint32_t o, uint32_t v) { wr32le(NFC + o, v); }

/* wait, 50 ms at the most, until (register & bit) is or is not set */
static int wait(uint32_t o, uint32_t bit, int set)
{
    uint64_t start, now, hz;

    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(start), "=r"(hz));
    do {
        if (!(nrd(o) & bit) == !set)
            return 0;
        __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(now));
    } while (now - start < hz / 20);
    kprintf("nand: the controller does not answer (register %x is %8x)\n", o, nrd(o));
    return -1;
}

static int send(uint32_t cmd)
{
    if (wait(NFC_ST, ST_FIFO_FULL, 0))
        return -1;
    nwr(NFC_ST, ST_CMD_INT);
    nwr(NFC_CMD, cmd);
    if (wait(NFC_ST, ST_CMD_INT, 1))
        return -1;
    nwr(NFC_ST, ST_CMD_INT);
    return 0;
}

/* clocks, pins and controller, whatever the boot loader left; then the chip's reset */
static int hw_init(void)
{
    /* MBUS gate open, bus reset released, module clock 50 MHz (600 MHz / 2 / 6; matched 37.5 MHz when hot, one unit) */
    wr32le(CCU + 0x804, 0xffffffff);
    wr32le(CCU + 0x82c, 0);
    wr32le(CCU + 0x810, 0);
    wr32le(CCU + 0x810, 0x81000105);
    wr32le(CCU + 0x82c, 0x00010001);

    /* PC0..PC15 to the NAND, pull-ups on chip-enable (PC3) and ready (PC5), drive level 1 */
    wr32le(PIO + 0x48, 0x22222222);
    wr32le(PIO + 0x4c, 0x22222222);
    wr32le(PIO + 0x50, (rd32le(PIO + 0x50) & ~0xfu) | 0x2);
    wr32le(PIO + 0x64, (rd32le(PIO + 0x64) & ~0xc40u) | 0x440);
    wr32le(PIO + 0x5c, 0x55555555);

    nwr(NFC_CTL, CTL_RESET);
    if (wait(NFC_CTL, CTL_RESET, 0))
        return -1;
    nwr(NFC_CTL, CTL_EN);                                       /* 8-bit bus, CE0, RB0 */
    nwr(NFC_ECC_CTL, nrd(NFC_ECC_CTL) & ~((1u << 0) | (1u << 9)));     /* raw: no ECC, no randomizer */
    nwr(NFC_ST, 0xffff);
    return send(CMD_SEND_CMD1 | CMD_WAIT_FLAG | 0xff);
}

static void copy_out(uint8_t *to, int n)
{
    for (int i = 0; i < n; i += 4) {
        uint32_t v = nrd(NFC_RAM0 + i);
        for (int k = 0; k < 4 && i + k < n; k++)
            to[i + k] = (uint8_t)(v >> (8 * k));
    }
}

static int read_id(uint8_t id[8])
{
    if (send(CMD_SEND_CMD1 | 0x90))
        return -1;
    nwr(NFC_ADDR_LO, 0);
    if (send(CMD_SEND_ADR | CMD_ADR_NUM(1)))
        return -1;
    nwr(NFC_CNT, 8);
    if (send(CMD_DATA_TRANS))
        return -1;
    copy_out(id, 8);
    return 0;
}

/*
 * The controller's own DMA, as trapdoor-linux's kmod/thea_nfc.c uses it: one descriptor per transfer, and which of a few
 * ways of running a raw transfer works is found by trying each against programmed I/O.
 */
#define MDMA_DLBA       0x200
#define MDMA_STA        0x204
#define MDMA_DONE       (1u << 0)
#define DESC_LAST       (1u << 2)
#define DESC_FIRST      (1u << 3)
#define CTL_RAM_METHOD  (1u << 14)          /* data goes by DMA, not through the controller RAM */
#define CTL_DMA_NORMAL  (1u << 15)          /* clear for the internal DMA */
#define CMD_DATA_SWAP   (1u << 26)

/* uncached: the second half of the 2 MB block that holds the USB driver's memory (main.c) */
#define DMA_DESC        0x46100000UL
#define DMA_PAGE        0x46101000UL

static const struct {
    uint32_t flags;
    int chunk;
} dma_modes[] = { { CMD_DATA_SWAP, 1024 },     /* the one that works on THE A1200 first: each that fails costs a wait */
                  { 0, THEA_RAW176 }, { 0, 1024 }, { CMD_DATA_SWAP, THEA_RAW176 } };
static int dma_mode = -1;               /* -1: programmed I/O */

static int dma_in(uint8_t *out, int mode)
{
    volatile uint32_t *desc = (volatile uint32_t *)DMA_DESC;
    int failed = 0;

    nwr(NFC_CTL, (nrd(NFC_CTL) | CTL_RAM_METHOD) & ~CTL_DMA_NORMAL);
    for (int off = 0; off < (int)THEA_RAW176 && !failed; off += dma_modes[mode].chunk) {
        int n = (int)THEA_RAW176 - off < dma_modes[mode].chunk ? (int)THEA_RAW176 - off : dma_modes[mode].chunk;

        desc[0] = DESC_FIRST | DESC_LAST;
        desc[1] = (uint32_t)n;
        desc[2] = (uint32_t)(DMA_PAGE + off);
        desc[3] = (uint32_t)DMA_DESC;
        nwr(MDMA_STA, MDMA_DONE);
        nwr(MDMA_DLBA, (uint32_t)DMA_DESC);     /* wr32le() orders the descriptor's writes before this one */
        nwr(NFC_CNT, n);
        failed = send(CMD_DATA_TRANS | dma_modes[mode].flags) || wait(MDMA_STA, MDMA_DONE, 1);
    }
    nwr(NFC_CTL, nrd(NFC_CTL) & ~CTL_RAM_METHOD);
    if (failed)
        return -1;
    __asm__ volatile("dsb sy");
    if (!((uintptr_t)out & 7))
        for (int i = 0; i < (int)THEA_RAW176 / 8; i++)
            ((uint64_t *)out)[i] = ((volatile uint64_t *)DMA_PAGE)[i];
    else
        for (int i = 0; i < (int)THEA_RAW176; i++)
            out[i] = ((volatile uint8_t *)DMA_PAGE)[i];
    return 0;
}

/* one raw page; row = block * 64 + page */
static int read_page(uint32_t row, uint8_t *out)
{
    if (send(CMD_SEND_CMD1 | 0x00))
        return -1;
    nwr(NFC_ADDR_LO, row << 16);        /* column 0 in the low half, row bits 15:0 in the high half */
    nwr(NFC_ADDR_HI, row >> 16);
    if (send(CMD_SEND_ADR | CMD_ADR_NUM(5)) || send(CMD_SEND_CMD1 | CMD_WAIT_FLAG | 0x30))
        return -1;
    if (dma_mode >= 0)
        return dma_in(out, dma_mode);
    for (int off = 0; off < (int)THEA_RAW176; off += 1024) {
        int n = (int)THEA_RAW176 - off < 1024 ? (int)THEA_RAW176 - off : 1024;
        nwr(NFC_CNT, n);
        if (send(CMD_DATA_TRANS))
            return -1;
        copy_out(out + off, n);
    }
    return 0;
}

#if defined(NAND_WRITE) || defined(NAND_SCRATCH)
#define CMD_ACCESS_DIR  (1u << 20)          /* data goes from the controller's RAM to the chip */
#define STATUS_FAIL     0x01
#define STATUS_READY    0x40
#define STATUS_WP_OFF   0x80
/* the module clock: erase and program at 9.375 MHz, as trapdoor-linux's driver does */
#define CLOCK_READ      0x81000105u
#define CLOCK_WRITE     0x81000307u

static int finish(int sent)
{
    int status = -1;

    for (int i = 0; !sent && i < 100000; i++) {
        if (send(CMD_SEND_CMD1 | 0x70))
            break;
        nwr(NFC_CNT, 1);
        if (send(CMD_DATA_TRANS))
            break;
        status = (int)(nrd(NFC_RAM0) & 0xff);
        if (status & STATUS_READY)
            break;
    }
    int ok = status >= 0 && (status & STATUS_READY) && (status & STATUS_WP_OFF) && !(status & STATUS_FAIL);
    if (sent) {                             /* cut off half way: stop it in the controller and the chip */
        nwr(NFC_CTL, CTL_RESET);
        wait(NFC_CTL, CTL_RESET, 0);
        nwr(NFC_CTL, CTL_EN);
        send(CMD_SEND_CMD1 | CMD_WAIT_FLAG | 0xff);
    }
    wr32le(CCU + 0x810, CLOCK_READ);
    if (!ok)
        kprintf("nand: the chip did not take it (status %x)\n", (uint32_t)status);
    return ok ? 0 : -1;
}

int nand_erase(uint32_t block)
{
    if (block >= THEA_BLOCKS || !MAY_CHANGE(block))
        return -1;
    wr32le(CCU + 0x810, CLOCK_WRITE);
    int sent = send(CMD_SEND_CMD1 | 0x60);
    if (!sent) {
        nwr(NFC_ADDR_LO, block * PPB);      /* three row-address cycles, no column */
        sent = send(CMD_SEND_ADR | CMD_ADR_NUM(3)) || send(CMD_SEND_CMD1 | CMD_WAIT_FLAG | 0xd0);
    }
    return finish(sent);
}

int nand_program(uint32_t row, const uint8_t *raw)
{
    if (row >= THEA_PAGES || !MAY_CHANGE(row / PPB))
        return -1;
    wr32le(CCU + 0x810, CLOCK_WRITE);
    int sent = send(CMD_SEND_CMD1 | 0x80);
    if (!sent) {
        nwr(NFC_ADDR_LO, row << 16);
        nwr(NFC_ADDR_HI, row >> 16);
        sent = send(CMD_SEND_ADR | CMD_ADR_NUM(5));
    }
    for (int off = 0; off < (int)THEA_RAW176 && !sent; off += 1024) {
        int n = (int)THEA_RAW176 - off < 1024 ? (int)THEA_RAW176 - off : 1024;
        for (int i = 0; i < n; i += 4)
            nwr(NFC_RAM0 + i, (uint32_t)raw[off + i] | (uint32_t)raw[off + i + 1] << 8 |
                              (uint32_t)raw[off + i + 2] << 16 | (uint32_t)raw[off + i + 3] << 24);
        nwr(NFC_CNT, n);
        sent = send(CMD_DATA_TRANS | CMD_ACCESS_DIR);
    }
    if (!sent)
        sent = send(CMD_SEND_CMD1 | CMD_WAIT_FLAG | 0x10);
    return finish(sent);
}
#endif

/* use DMA only in a way that gives the same bytes as programmed I/O, on pages of every position over several blocks */
static void dma_probe(void)
{
    static uint8_t pio[THEA_RAW176] __attribute__((aligned(8))), got[THEA_RAW176] __attribute__((aligned(8)));
    static int tried;

    if (tried)
        return;
    tried = 1;
    for (int mode = 0; mode < (int)(sizeof dma_modes / sizeof *dma_modes); mode++) {
        int i;
        for (i = 0; i < 64; i++) {
            uint32_t row = 242 * 64 + i * 61;
            dma_mode = -1;
            if (read_page(row, pio))
                break;
            memset(got, 0xa5, sizeof got);
            memset((void *)DMA_PAGE, 0xa5, THEA_RAW176);
            dma_mode = mode;
            if (read_page(row, got) || memcmp(pio, got, sizeof pio))
                break;
        }
        if (i == 64) {
            kprintf("nand: DMA reads on (mode %d)\n", mode);
            return;
        }
        kprintf("nand: DMA mode %d is no good (page %d of the test)\n", mode, i);
        dma_mode = -1;
        hw_init();
    }
    kprintf("nand: no DMA, reading by programmed I/O\n");
}
#endif

const char *nand_open(uint8_t id[8])
{
    static const uint8_t known[5] = { 0x98, 0xdc, 0x91, 0x15, 0x76 };
    static int tables;

    if (!tables) {
        thea_nand_init();
        tables = 1;
    }
    if (hw_init() || read_id(id))
        return "the NAND does not answer";
#ifdef QEMU
    (void)known;
#else
    if (memcmp(id, known, sizeof known))
        return "this NAND chip is not the known one";
    dma_probe();
#endif
    return 0;
}

int nand_read(uint32_t row, uint8_t *out)
{
    return read_page(row, out);
}

uint32_t nand_blocks(void)
{
#ifdef QEMU
    return fake_blocks();
#else
    return THEA_BLOCKS;
#endif
}

static uint32_t crc32_add(uint32_t c, const uint8_t *p, int n)
{
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++)
            c = c >> 1 ^ (0xedb88320 & -(c & 1));
    }
    return c;
}

static uint8_t raw[THEA_RAW176], plain[THEA_RAW176], clean[THEA_RAW176];

/* One block, each page as trapdoor-linux's backup would save it, so that the sum can be compared with a backup file:
 * as read if it passes its error correction, rebuilt if bits had flipped, all 0xFF if blank. A page that will not
 * decode (boot0 has another format) is taken as read. */
static int sum_block(uint32_t b)
{
    uint32_t crc = 0xffffffff;
    int good = 0, fixed = 0, blank = 0, other = 0, marked = 0;

    for (int p = 0; p < PPB; p++) {
        const uint8_t *keep = raw;
        int n = THEA_PAGE_BAD_ECC;

        for (int t = 0; t < 3 && n == THEA_PAGE_BAD_ECC; t++) {
            if (read_page(b * PPB + p, raw))
                return -1;
            n = thea_page_decode176(raw, p, plain);
        }
        if ((p == 0 || p == 1 || p == 63) && thea_page_marked(raw))
            marked = 1;
        if (n == THEA_PAGE_ERASED) {
            memset(clean, 0xff, sizeof clean);
            keep = clean;
            blank++;
        } else if (n == 0) {
            good++;
        } else if (n > 0) {
            thea_page_encode176(plain, plain + THEA_DATA_SIZE, p, clean);
            keep = clean;
            fixed++;
        } else {
            other++;
        }
        crc = crc32_add(crc, keep, THEA_RAW176);
    }
    kprintf("block %4x: %8x  good %d, repaired %d, blank %d, as read %d%s\n", b, ~crc, good, fixed, blank, other,
            marked ? ", MARKED BAD" : "");
    return 0;
}

static void show_page(uint32_t row)
{
    if (read_page(row, raw))
        return;
    int n = thea_page_decode176(raw, row % PPB, plain);
    if (n == THEA_PAGE_ERASED) {
        kprintf("page %x: blank\n", row);
        return;
    }
    if (n == THEA_PAGE_BAD_ECC)
        kprintf("page %x: does not decode\n", row);
    else
        kprintf("page %x: %d bits repaired\n", row, n);
    for (int i = 0; i < 64; i += 16) {
        kprintf("%4x:", i);
        for (int k = 0; k < 16; k++)
            kprintf(" %2x", (n < 0 ? raw : plain)[i + k]);
        kprintf("\n");
    }
}

#ifdef NAND_SCRATCH
/* bits that are not as meant, over the whole block; meant 0 is a blank block. -1 if a page cannot be read */
static int wrong_bits(int pattern)
{
    int total = 0;

    for (int p = 0; p < PPB; p++) {
        uint32_t x = 0x9e3779b9u * (uint32_t)(p + 1);
        if (read_page(SCRATCH * PPB + p, raw))
            return -1;
        for (int i = 0; i < (int)THEA_RAW176; i++) {
            uint8_t meant = 0xff;
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            if (pattern && i != 0 && i != 2048)         /* where a maker's mark would be stays blank */
                meant = (uint8_t)x;
            for (unsigned v = raw[i] ^ meant; v; v &= v - 1)
                total++;
        }
    }
    return total;
}

/* erase, write a pattern, read it back, erase again: the block ends as blank as it was found */
static void scratch(void)
{
    int n;

    for (int p = 0; p < PPB; p++)
        if ((p == 0 || p == 1 || p == 63) && (read_page(SCRATCH * PPB + p, raw) || thea_page_marked(raw))) {
            kprintf("scratch: block %d is marked or cannot be read: left alone\n", SCRATCH);
            return;
        }
    n = wrong_bits(0);
    if (n < 0 || n > 64) {
        kprintf("scratch: block %d is not blank (%d bits): left alone\n", SCRATCH, n);
        return;
    }
    kprintf("scratch: block %d is blank (%d stray bits); erasing\n", SCRATCH, n);
    if (nand_erase(SCRATCH)) {
        kprintf("scratch: FAILED: erase\n");
        return;
    }
    kprintf("scratch: after erase %d bits are not blank; writing\n", wrong_bits(0));
    int failed = 0;
    for (int p = 0; p < PPB && !failed; p++) {
        uint32_t x = 0x9e3779b9u * (uint32_t)(p + 1);
        for (int i = 0; i < (int)THEA_RAW176; i++) {
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            clean[i] = i != 0 && i != 2048 ? (uint8_t)x : 0xff;
        }
        failed = nand_program(SCRATCH * PPB + p, clean);
    }
    n = wrong_bits(1);
    kprintf("scratch: %s, %d of %d bits read back wrong; erasing again\n", failed ? "a write FAILED" : "written", n,
            PPB * THEA_RAW176 * 8);
    if (nand_erase(SCRATCH)) {
        kprintf("scratch: FAILED: the last erase\n");
        return;
    }
    int left = wrong_bits(0);
    kprintf("scratch: %s: blank again but for %d bits\n",
            !failed && n >= 0 && n <= 64 && left >= 0 && left <= 64 ? "PASSED" : "FAILED", left);
}
#endif

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

void nand_command(const char *what, int has_first, uint64_t first, int has_count, uint64_t count)
{
    static int ready;
    uint8_t id[8];

#ifdef NAND_SCRATCH
    if (same(what, "scratch")) {
        thea_nand_init();
        if (!hw_init())
            scratch();
        return;
    }
#endif
    if (!same(what, "id") && !(has_first && (same(what, "page") || same(what, "sum")))) {
        kprintf("nand id, nand page PAGE, or nand sum BLOCK [COUNT]\n");
        return;
    }
    if (!ready) {
        thea_nand_init();
        ready = 1;
    }
    if (hw_init())
        return;
    if (same(what, "id")) {
        if (!read_id(id))
            kprintf("NAND ID: %2x %2x %2x %2x %2x %2x %2x %2x\n", id[0], id[1], id[2], id[3], id[4], id[5], id[6], id[7]);
    } else if (same(what, "page")) {
        if (first < THEA_PAGES)
            show_page((uint32_t)first);
    } else {
        if (!has_count || !count)
            count = 1;
        for (uint64_t i = 0; i < count && i < MAX_BLOCKS && first + i < THEA_BLOCKS; i++)
            if (sum_block((uint32_t)(first + i)))
                break;
    }
}
