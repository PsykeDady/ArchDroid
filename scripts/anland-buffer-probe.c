/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Read-only producer-side probe for the frozen Anland display protocol.
 * It receives the Android buffer descriptors exactly as KWin does, then checks
 * their dma-buf identity, read synchronization and CPU mapping. It never writes
 * the allocation or signals a completed frame.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/dma-buf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/eventfd.h>
#include <unistd.h>

enum {
    CTRL_MSG_PRODUCER_HELLO = 2,
    CTRL_MSG_SCREEN_INFO = 7,
    CTRL_MSG_PICKUP_FDS = 9,
    CTRL_MSG_FDS_READY = 10,
    DATA_MSG_BUFS_READY = 200,
    MAX_BUFS = 8,
    HELLO_FDS = 5,
};

struct ctrl_msg { uint32_t type, size; } __attribute__((packed));
struct screen_info { uint32_t width, height, format, refresh; } __attribute__((packed));
struct data_msg { uint32_t type, size; } __attribute__((packed));
struct buf_info {
    uint32_t stride, width, height, format;
    uint64_t modifier;
    uint32_t offset;
} __attribute__((packed));

static int read_all(int fd, void *buf, size_t size)
{
    unsigned char *p = buf;
    while (size) {
        const ssize_t n = read(fd, p, size);
        if (n <= 0) return -1;
        p += n;
        size -= (size_t)n;
    }
    return 0;
}

static int send_fds(int fd, const void *data, size_t size, const int *fds, size_t fd_count)
{
    struct iovec iov = { .iov_base = (void *)data, .iov_len = size };
    char control[CMSG_SPACE(sizeof(int) * MAX_BUFS)] = {0};
    struct msghdr msg = {
        .msg_iov = &iov, .msg_iovlen = 1,
        .msg_control = control,
        .msg_controllen = fds ? CMSG_SPACE(sizeof(int) * fd_count) : 0,
    };
    if (fds) {
        struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
        cmsg->cmsg_level = SOL_SOCKET;
        cmsg->cmsg_type = SCM_RIGHTS;
        cmsg->cmsg_len = CMSG_LEN(sizeof(int) * fd_count);
        memcpy(CMSG_DATA(cmsg), fds, sizeof(int) * fd_count);
    }
    return sendmsg(fd, &msg, MSG_NOSIGNAL) == (ssize_t)size ? 0 : -1;
}

static int recv_fds(int fd, void *data, size_t size, int *fds, size_t capacity, size_t *received)
{
    struct iovec iov = { .iov_base = data, .iov_len = size };
    char control[CMSG_SPACE(sizeof(int) * MAX_BUFS)] = {0};
    struct msghdr msg = {
        .msg_iov = &iov, .msg_iovlen = 1,
        .msg_control = control, .msg_controllen = sizeof(control),
    };
    const ssize_t n = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC);
    if (n != (ssize_t)size || (msg.msg_flags & (MSG_CTRUNC | MSG_TRUNC))) return -1;
    *received = 0;
    for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg); cmsg; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
        if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS) continue;
        const size_t count = (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        if (count > capacity) return -1;
        memcpy(fds, CMSG_DATA(cmsg), count * sizeof(int));
        *received = count;
        break;
    }
    return 0;
}

static int connect_socket(const char *path)
{
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    if (strlen(path) >= sizeof(addr.sun_path)) return -1;
    memcpy(addr.sun_path, path, strlen(path) + 1);
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        if (fd >= 0) close(fd);
        return -1;
    }
    return fd;
}

static void inspect_buffer(unsigned int index, int fd, const struct buf_info *info)
{
    struct stat st;
    const uint64_t expected = (uint64_t)info->offset + (uint64_t)info->stride * info->height;
    printf("BUFFER index=%u fd=%d width=%u height=%u format=%u stride=%u offset=%u modifier=%" PRIu64,
           index, fd, info->width, info->height, info->format, info->stride, info->offset, info->modifier);
    if (fstat(fd, &st) != 0) {
        printf(" fstat_errno=%d\n", errno);
        return;
    }
    printf(" inode=%ju size=%jd expected_min=%" PRIu64, (uintmax_t)st.st_ino, (intmax_t)st.st_size, expected);

    struct dma_buf_sync sync = { .flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ };
    const int sync_start = ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
    const int sync_start_errno = errno;
    size_t map_size = (st.st_size > 0 && (uintmax_t)st.st_size <= SIZE_MAX) ? (size_t)st.st_size : 4096;
    void *map = mmap(NULL, map_size, PROT_READ, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        printf(" sync_start=%d/%d mmap_errno=%d\n", sync_start, sync_start_errno, errno);
    } else {
        const unsigned char *bytes = map;
        uint64_t sample = 0;
        const size_t limit = map_size < 4096 ? map_size : 4096;
        for (size_t i = 0; i < limit; i++) sample = sample * 131 + bytes[i];
        printf(" sync_start=%d/%d mmap=OK sample_hash=%" PRIu64, sync_start, sync_start_errno, sample);
        munmap(map, map_size);
        putchar('\n');
    }
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
    if (sync_start == 0 && ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync) != 0)
        fprintf(stderr, "DMA_BUF_SYNC_END fd=%d: %s\n", fd, strerror(errno));
}

/* Opt-in presentation diagnostic: write only an Android-owned dequeued slot,
 * bracket the CPU access, then use the ordinary producer fence handshake. */
static int present_cpu_pattern(int buffer_fd, const struct buf_info *info, int selection_fd, int ready_fd, int fence_fd)
{
    const size_t size = (size_t)info->stride * info->height;
    struct dma_buf_sync sync = { .flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_RW };
    if (ioctl(buffer_fd, DMA_BUF_IOCTL_SYNC, &sync) != 0) {
        fprintf(stderr, "CPU_PRESENT sync-start: %s\n", strerror(errno));
        return -1;
    }
    unsigned char *pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, buffer_fd, 0);
    if (pixels == MAP_FAILED) {
        fprintf(stderr, "CPU_PRESENT mmap: %s\n", strerror(errno));
        sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW;
        ioctl(buffer_fd, DMA_BUF_IOCTL_SYNC, &sync);
        return -1;
    }
    for (uint32_t y = 0; y < info->height; y++) {
        for (uint32_t x = 0; x < info->width; x++) {
            unsigned char *p = pixels + (size_t)y * info->stride + (size_t)x * 4;
            p[0] = (unsigned char)(x * 255u / info->width);
            p[1] = (unsigned char)(y * 255u / info->height);
            p[2] = 0x80;
            p[3] = 0xff;
        }
    }
    munmap(pixels, size);
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW;
    if (ioctl(buffer_fd, DMA_BUF_IOCTL_SYNC, &sync) != 0) {
        fprintf(stderr, "CPU_PRESENT sync-end: %s\n", strerror(errno));
        return -1;
    }
    volatile uint32_t *selection = mmap(NULL, sizeof(*selection), PROT_READ | PROT_WRITE, MAP_SHARED, selection_fd, 0);
    if (selection == MAP_FAILED) {
        fprintf(stderr, "CPU_PRESENT selection mmap: %s\n", strerror(errno));
        return -1;
    }
    *selection = 0;
    munmap((void *)selection, sizeof(*selection));
    if (eventfd_write(ready_fd, 1) != 0 || send(fence_fd, "P", 1, MSG_NOSIGNAL) != 1) {
        fprintf(stderr, "CPU_PRESENT signal: %s\n", strerror(errno));
        return -1;
    }
    puts("CPU_PRESENT=OK buffer=0 pattern=linux-cpu-gradient");
    return 0;
}

int main(int argc, char **argv)
{
    const char *path = argc == 2 ? argv[1] : getenv("ANLAND_SOCKET");
    if (!path || !*path) { fputs("usage: anland-buffer-probe SOCKET\n", stderr); return 2; }
    const int ctrl = connect_socket(path);
    if (ctrl < 0) { fprintf(stderr, "connect %s: %s\n", path, strerror(errno)); return 1; }

    const struct ctrl_msg hello = { CTRL_MSG_PRODUCER_HELLO, 0 };
    struct ctrl_msg reply;
    struct screen_info screen;
    if (send_fds(ctrl, &hello, sizeof(hello), NULL, 0) || read_all(ctrl, &reply, sizeof(reply)) ||
        reply.type != CTRL_MSG_SCREEN_INFO || reply.size != sizeof(screen) || read_all(ctrl, &screen, sizeof(screen))) {
        fputs("screen handshake failed\n", stderr); close(ctrl); return 1;
    }
    printf("SCREEN width=%u height=%u format=%u refresh=%u\n", screen.width, screen.height, screen.format, screen.refresh);
    const struct ctrl_msg pickup = { CTRL_MSG_PICKUP_FDS, 0 };
    int hello_fds[HELLO_FDS] = {-1, -1, -1, -1, -1};
    size_t hello_count = 0;
    if (send_fds(ctrl, &pickup, sizeof(pickup), NULL, 0) ||
        recv_fds(ctrl, &reply, sizeof(reply), hello_fds, HELLO_FDS, &hello_count) ||
        reply.type != CTRL_MSG_FDS_READY || hello_count != HELLO_FDS) {
        fprintf(stderr, "FD pickup failed: type=%u count=%zu errno=%d\n", reply.type, hello_count, errno);
        close(ctrl); return 1;
    }
    printf("HELLO_FDS count=%zu buffer_ready=%d fence=%d data=%d selection_shm=%d audio=%d\n",
           hello_count, hello_fds[0], hello_fds[1], hello_fds[2], hello_fds[3], hello_fds[4]);

    struct data_msg data;
    int buffers[MAX_BUFS];
    size_t buffer_count = 0;
    if (recv_fds(hello_fds[2], &data, sizeof(data), buffers, MAX_BUFS, &buffer_count) ||
        data.type != DATA_MSG_BUFS_READY || data.size != buffer_count * sizeof(struct buf_info) ||
        buffer_count == 0 || read_all(hello_fds[2], &(struct buf_info){0}, 0)) {
        fprintf(stderr, "buffer packet failed: type=%u size=%u fds=%zu errno=%d\n", data.type, data.size, buffer_count, errno);
        for (size_t i = 0; i < HELLO_FDS; i++) close(hello_fds[i]);
        close(ctrl); return 1;
    }
    struct buf_info infos[MAX_BUFS];
    if (read_all(hello_fds[2], infos, data.size)) {
        fputs("buffer metadata read failed\n", stderr);
        for (size_t i = 0; i < buffer_count; i++) close(buffers[i]);
        for (size_t i = 0; i < HELLO_FDS; i++) close(hello_fds[i]);
        close(ctrl); return 1;
    }
    for (size_t i = 0; i < buffer_count; i++) inspect_buffer((unsigned int)i, buffers[i], &infos[i]);
    int present_result = 0;
    if (getenv("ANLAND_BUFFER_PROBE_PRESENT"))
        present_result = present_cpu_pattern(buffers[0], &infos[0], hello_fds[3], hello_fds[0], hello_fds[1]);
    for (size_t i = 0; i < buffer_count; i++) close(buffers[i]);
    for (size_t i = 0; i < HELLO_FDS; i++) close(hello_fds[i]);
    close(ctrl);
    return present_result == 0 ? 0 : 1;
}
