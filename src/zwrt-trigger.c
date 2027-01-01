/*
 * zwrt-trigger.c - Tiny static AArch64 helper for stock saf LXC container.
 *
 * Since saf shares the host network namespace (lxc.network.type = none),
 * connect to stock host telnetd (192.168.1.1:23, running in init_pid_ns),
 * authenticate, and launch ubi0_3:/ab/host_boot.sh on the host.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define IAC  255
#define DONT 254
#define DO   253
#define WONT 252
#define WILL 251
#define SB   250
#define SE   240

static size_t process_iac(int fd, const uint8_t *in, size_t len, uint8_t *out) {
    size_t i = 0, o = 0;
    while (i < len) {
        if (in[i] == IAC) {
            if (i + 1 >= len) break;
            uint8_t cmd = in[i + 1];
            if (cmd == IAC) {
                out[o++] = IAC;
                i += 2;
            } else if (cmd == DO || cmd == DONT || cmd == WILL || cmd == WONT) {
                if (i + 2 >= len) break;
                uint8_t opt = in[i + 2];
                uint8_t reply[3];
                if (cmd == DO) {
                    reply[0] = IAC; reply[1] = WONT; reply[2] = opt;
                    (void)send(fd, reply, 3, 0);
                } else if (cmd == WILL) {
                    reply[0] = IAC; reply[1] = DONT; reply[2] = opt;
                    (void)send(fd, reply, 3, 0);
                }
                i += 3;
            } else if (cmd == SB) {
                size_t j = i + 2;
                while (j + 1 < len && !(in[j] == IAC && in[j + 1] == SE)) j++;
                i = (j + 1 < len) ? (j + 2) : len;
            } else {
                i += 2;
            }
        } else {
            out[o++] = in[i++];
        }
    }
    return o;
}

static int wait_for_str(int fd, const char *s1, const char *s2, int timeout_ms) {
    char buf[4096];
    size_t used = 0;
    uint8_t raw[1024], clean[1024];
    struct timeval start, now;
    gettimeofday(&start, NULL);

    while (1) {
        gettimeofday(&now, NULL);
        long elapsed = (now.tv_sec - start.tv_sec) * 1000L + (now.tv_usec - start.tv_usec) / 1000L;
        if (elapsed >= timeout_ms) return -1;
        long rem = timeout_ms - elapsed;
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        struct timeval tv;
        tv.tv_sec = rem / 1000L;
        tv.tv_usec = (rem % 1000L) * 1000L;
        int r = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (r > 0 && FD_ISSET(fd, &rfds)) {
            ssize_t n = recv(fd, raw, sizeof(raw), 0);
            if (n <= 0) return -1;
            size_t cn = process_iac(fd, raw, (size_t)n, clean);
            if (used + cn >= sizeof(buf) - 1) {
                size_t keep = sizeof(buf) / 2;
                memmove(buf, buf + used - keep, keep);
                used = keep;
            }
            if (cn > 0) {
                memcpy(buf + used, clean, cn);
                used += cn;
                buf[used] = '\0';
                if (s1 && strstr(buf, s1)) return 0;
                if (s2 && strstr(buf, s2)) return 0;
            }
        }
    }
}

static int send_all(int fd, const char *s) {
    size_t len = strlen(s), off = 0;
    while (off < len) {
        ssize_t n = send(fd, s + off, len - off, 0);
        if (n <= 0) return -1;
        off += (size_t)n;
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *host = (argc > 1) ? argv[1] : "192.168.1.1";
    const char *user = (argc > 2) ? argv[2] : "root";
    const char *pass = (argc > 3) ? argv[3] : "Zte521";

    int fd = -1;
    for (int attempt = 0; attempt < 20; attempt++) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return 1;
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(23);
        if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
            close(fd);
            return 2;
        }
        if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) break;
        close(fd);
        fd = -1;
        sleep(1);
    }
    if (fd < 0) {
        fprintf(stderr, "zwrt-trigger: cannot connect to %s:23\n", host);
        return 3;
    }

    if (wait_for_str(fd, "Login:", "login:", 8000) != 0) {
        fprintf(stderr, "zwrt-trigger: no login prompt\n");
        close(fd);
        return 4;
    }
    send_all(fd, user);
    send_all(fd, "\n");

    if (wait_for_str(fd, "Password:", "password:", 8000) != 0) {
        fprintf(stderr, "zwrt-trigger: no password prompt\n");
        close(fd);
        return 5;
    }
    send_all(fd, pass);
    send_all(fd, "\n");

    if (wait_for_str(fd, "# ", "/ #", 8000) != 0) {
        fprintf(stderr, "zwrt-trigger: no shell prompt\n");
        close(fd);
        return 6;
    }

    const char *cmd =
        "mkdir -p /tmp/zb && mount -t ubifs -o ro ubi0_3 /tmp/zb && "
        "cp /tmp/zb/ab/host_boot.sh /tmp/host_boot.sh && umount /tmp/zb && "
        "sh /tmp/host_boot.sh >/tmp/zwrt_boot.log 2>&1 &\n";
    send_all(fd, cmd);
    sleep(2);
    send_all(fd, "exit\n");
    usleep(300000);
    close(fd);
    return 0;
}
