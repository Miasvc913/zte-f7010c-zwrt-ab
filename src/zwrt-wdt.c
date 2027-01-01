/*
 * zwrt-wdt.c - Minimal ZTE ZX279131 dual hardware watchdog control (WDT0/WDT1)
 *
 * Registers (confirmed from stock 4.19 zx_wdt disassembly & ZWRT zx279133_wdt.c):
 *   WDT0 base = 0x14f09000, WDT1 base = 0x14f0a000
 *   +0x18 WDT_FEED : readl -> writel(0x12340000 | (val ^ 0x3c))
 *   +0x1c WDT_LOCK : writel(0x12340000) stops watchdog
 *
 * Usage:
 *   zwrt-wdt stop   - stop both hardware watchdogs
 *   zwrt-wdt feed   - kick both hardware watchdogs once
 *   zwrt-wdt status - print lock/feed registers of both watchdogs
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define WDT0_BASE   0x14f09000UL
#define WDT1_BASE   0x14f0a000UL
#define WDT_SIZE    0x1000UL
#define WDT_FEED    0x18U
#define WDT_LOCK    0x1cU
#define WDT_KEY     0x12340000U
#define WDT_FMASK   0x3cU

static int op_wdt(int fd, unsigned long base, const char *cmd) {
    void *m = mmap(NULL, WDT_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)base);
    if (m == MAP_FAILED) {
        fprintf(stderr, "mmap 0x%lx failed: %s\n", base, strerror(errno));
        return -1;
    }
    volatile uint32_t *feed = (volatile uint32_t *)((uint8_t *)m + WDT_FEED);
    volatile uint32_t *lock = (volatile uint32_t *)((uint8_t *)m + WDT_LOCK);

    if (strcmp(cmd, "stop") == 0) {
        *lock = WDT_KEY;
        (void)*lock;
    } else if (strcmp(cmd, "feed") == 0) {
        uint32_t v = *feed;
        *feed = WDT_KEY | (v ^ WDT_FMASK);
        (void)*feed;
    } else if (strcmp(cmd, "status") == 0) {
        printf("WDT@0x%lx: feed=0x%08x lock=0x%08x\n", base, *feed, *lock);
    }
    munmap(m, WDT_SIZE);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2 || (strcmp(argv[1], "stop") != 0 &&
                      strcmp(argv[1], "feed") != 0 &&
                      strcmp(argv[1], "status") != 0)) {
        fprintf(stderr, "Usage: %s <stop|feed|status>\n", argv[0]);
        return 2;
    }
    int fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) {
        perror("open /dev/mem");
        return 1;
    }
    int r0 = op_wdt(fd, WDT0_BASE, argv[1]);
    int r1 = op_wdt(fd, WDT1_BASE, argv[1]);
    close(fd);
    return (r0 == 0 && r1 == 0) ? 0 : 1;
}
