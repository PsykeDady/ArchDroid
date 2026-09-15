/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Minimal producer-side handshake probe for the Anland 5.13.3 display
 * protocol. It intentionally stops before requesting Android buffer FDs.
 * Wire values and layout are documented in docs/kwin-android-port.md.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

enum { CTRL_MSG_PRODUCER_HELLO = 2, CTRL_MSG_SCREEN_INFO = 7 };
struct ctrl_msg { uint32_t type; uint32_t size; } __attribute__((packed));
struct screen_info { uint32_t width, height, format, refresh; } __attribute__((packed));

static int read_all(int fd, void *buf, size_t length)
{
    unsigned char *p = buf;
    while (length) {
        ssize_t n = read(fd, p, length);
        if (n <= 0) return -1;
        p += n;
        length -= (size_t)n;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *path = argc == 2 ? argv[1] : getenv("ANLAND_SOCKET");
    if (!path || !*path) {
        fprintf(stderr, "usage: %s SOCKET_PATH\n", argv[0]);
        return 2;
    }
    if (strlen(path) >= sizeof(((struct sockaddr_un *)0)->sun_path)) {
        fputs("socket path too long\n", stderr);
        return 2;
    }
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    memcpy(address.sun_path, path, strlen(path) + 1);
    if (fd < 0 || connect(fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
        fprintf(stderr, "connect: %s\n", strerror(errno));
        return 1;
    }
    const struct ctrl_msg hello = { CTRL_MSG_PRODUCER_HELLO, 0 };
    struct ctrl_msg reply;
    struct screen_info screen;
    if (write(fd, &hello, sizeof(hello)) != sizeof(hello)
        || read_all(fd, &reply, sizeof(reply)) || read_all(fd, &screen, sizeof(screen))) {
        fprintf(stderr, "handshake: %s\n", strerror(errno));
        close(fd);
        return 1;
    }
    close(fd);
    if (reply.type != CTRL_MSG_SCREEN_INFO || reply.size != sizeof(screen)) {
        fprintf(stderr, "unexpected reply type=%u size=%u\n", reply.type, reply.size);
        return 1;
    }
    printf("ANLAND_PRODUCER_HANDSHAKE=OK width=%u height=%u format=%u refresh=%u\n",
           screen.width, screen.height, screen.format, screen.refresh);
    return 0;
}
