/*
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * app/ftp_files.c on a PC: its ns_* calls are real sockets and the stick is an image file. Port 21 becomes $FTPPORT
 * (2121). From BareMetal1200's ftptest.   usage: ftpserver image password [--init]
 *
 * SIGUSR1 moves the clock on 400 seconds, SIGUSR2 makes the machine busy and then not, SIGHUP is Esc during an upload.
 * SIGALRM changes the stick for the image $FTPSECOND, so quickly that nothing sees a moment without one.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ftp_files.h"
#include "ftp/ftp.h"
#include "net.h"
#include "store_h6.h"

static int image = -1, port_21 = 2121;
static uint32_t sectors;
static volatile sig_atomic_t skipped, stopping, busy, escaped, swapped;
static uint32_t number = 1;
static uint32_t written_limit = ~0u, written;

static int raw(uint32_t lba, uint32_t count, void *data, int write)
{
    if (!count || lba >= sectors || count > sectors - lba)
        return -1;
    off_t at = (off_t)lba * 512;
    size_t n = (size_t)count * 512;
    if (!write)
        return pread(image, data, n, at) == (ssize_t)n ? 0 : -1;
    /* $FTPCUT: the power goes after so many sectors written */
    for (uint32_t i = 0; i < count; i++) {
        if (written++ >= written_limit)
            _exit(9);
        if (pwrite(image, (char *)data + 512 * i, 512, at + 512 * i) != 512)
            return -1;
    }
    return 0;
}

/* ---- the machine ---- */

uint32_t usb_h6_disk_sectors(void) { return sectors; }
uint32_t usb_h6_disk_number(void) { return number; }
int usb_h6_disk_flush(void) { return 0; }
int usb_h6_disk(uint32_t lba, uint32_t count, void *data, int write) { return raw(lba, count, data, write); }
int ftp_files_busy(void) { return busy; }

/* ---- net.h over the PC's sockets: a socket number is the descriptor ---- */

static int failed(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK ? -NS_EWOULDBLOCK : errno == ECONNRESET ? -NS_ECONNRESET :
           errno == EPIPE ? -NS_EPIPE : -NS_EINVAL;
}

static int ready_socket(int fd)
{
    fcntl(fd, F_SETFL, O_NONBLOCK);
    return fd;
}

int ns_socket(int type)
{
    (void)type;
    int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    if (fd < 0)
        return -NS_EMFILE;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    return ready_socket(fd);
}

int ns_keep(int s) { (void)s; return 0; }
int ns_close(int s) { return close(s) ? -NS_EBADF : 0; }

int ns_bind(int s, uint32_t ip, uint16_t port)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port == 21 ? port_21 : port),
                             .sin_addr.s_addr = htonl(ip) };
    return bind(s, (void *)&a, sizeof a) ? -NS_EADDRINUSE : 0;
}

int ns_listen(int s, int backlog) { return listen(s, backlog) ? -NS_EINVAL : 0; }

int ns_accept(int s, uint32_t *ip, uint16_t *port)
{
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    int fd = accept(s, (void *)&a, &n);
    if (fd < 0)
        return failed();
    *ip = ntohl(a.sin_addr.s_addr);
    *port = ntohs(a.sin_port);
    return ready_socket(fd);
}

int ns_send(int s, const void *data, uint32_t length)
{
    ssize_t n = send(s, data, length, MSG_NOSIGNAL);
    return n < 0 ? failed() : (int)n;
}

int ns_recv(int s, void *data, uint32_t length, int flags)
{
    (void)flags;
    ssize_t n = recv(s, data, length, 0);
    return n < 0 ? failed() : (int)n;
}

int ns_setopt(int s, int option, int value)
{
    if (option == NS_OPT_LINGER0) {
        struct linger l = { value, 0 };
        setsockopt(s, SOL_SOCKET, SO_LINGER, &l, sizeof l);
    }
    return 0;
}

int ns_getsockname(int s, uint32_t *ip, uint16_t *port)
{
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    if (getsockname(s, (void *)&a, &n))
        return -NS_EBADF;
    *ip = ntohl(a.sin_addr.s_addr);
    *port = ntohs(a.sin_port);
    return 0;
}

/* ---- */

static void later(int sig) { (void)sig; skipped++; }
static void stop(int sig) { (void)sig; stopping = 1; }
static void toggle(int sig) { (void)sig; busy = !busy; }
static void escape(int sig) { (void)sig; escaped = 1; }
static void swap(int sig) { (void)sig; swapped = 1; }

int main(int argc, char **argv)
{
    struct stat st;

    if (argc < 3 || (image = open(argv[1], O_RDWR)) < 0 || fstat(image, &st)) {
        fprintf(stderr, "usage: ftpserver image password [--init]\n");
        return 2;
    }
    sectors = (uint32_t)(st.st_size / 512);

    if (argc > 3 && !strcmp(argv[3], "--init")) {
        static const char *const folders[] = { "trapdoor", "trapdoor/bin", "trapdoor/floppies",
                                               "trapdoor/shared", "trapdoor/harddrives", "outside" };
        const h6_store_t *store = h6_store(raw, 0, 0);
        for (int i = 0; i < 6; i++)
            if (store->make_dir(folders[i]))
                return 1;
        char err[80] = "";
        if (h6_write_file(raw, "secret.txt", "not for ftp\n", 12, err, sizeof err) ||
            h6_write_file(raw, "outside/secret.txt", "not for ftp\n", 12, err, sizeof err)) {
            fprintf(stderr, "%s\n", err);
            return 1;
        }
        return 0;
    }

    if (getenv("FTPPORT"))
        port_21 = atoi(getenv("FTPPORT"));
    if (getenv("FTPCUT"))
        written_limit = (uint32_t)strtoul(getenv("FTPCUT"), 0, 10);
    signal(SIGUSR1, later);
    signal(SIGTERM, stop);
    signal(SIGUSR2, toggle);
    signal(SIGHUP, escape);
    signal(SIGALRM, swap);
    signal(SIGPIPE, SIG_IGN);

    static h6_access_t access;
    char text[200];
    int n = snprintf(text, sizeof text, "# settings\r\nftp = on\r\npassword= %s \r\n", argv[2]);
    h6_access_parse(&access, text, (uint32_t)n, 0);
    ftp_files_start(raw, &access.password);
    puts("ON");
    fflush(stdout);
    while (!stopping) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        if (swapped) {
            swapped = 0;
            number++;
            image = open(getenv("FTPSECOND"), O_RDWR);
        }
        if (!getenv("FTPBLIND") && ftp_files_stick_gone())      /* blind: only the writes themselves are guarded */
            ftp_files_cancel();
        if (escaped) {
            escaped = 0;
            ftp_files_cancel();
        }
        ftp_files_poll((uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000) + (uint32_t)skipped * 400000u);
        usleep(100);
    }
    return 0;
}
