// ArchDroid: userspace stand-in for /dev/udmabuf (LD_PRELOAD).
//
// KWin >= 6.8 renders without a GPU only through its "software render device"
// (Mesa llvmpipe via EGL_MESA_device_software), which it enables only when
// /dev/udmabuf opens. On Android that node is root-only. KWin and llvmpipe use
// udmabuf solely to turn a sealed memfd into a "dma-buf" FD that is later
// mmap()ed on the CPU; llvmpipe imports dma-bufs with lseek()+mmap(), which
// works on the memfd itself. So:
//   open("/dev/udmabuf")            -> placeholder memfd, remembered
//   fstat(placeholder)              -> character device 10:125 (KWin's device id)
//   ioctl(placeholder, UDMABUF_CREATE, {memfd, offset 0}) -> dup(memfd)
//   ioctl(non-dma-buf, DMA_BUF_IOCTL_SYNC) -> 0 (CPU memory is coherent)
// Non-zero offsets are refused (EINVAL): callers fall back to plain copies.
//
// With ARCHDROID_GPU_BUFFERS=1 (session.sh, after gpu-probe) KWin draws on the GPU, which cannot
// use a memfd. KWin's own buffers (memfd_create("udmabuf"), then ftruncate) become real dma-bufs
// from /dev/dma_heap/system, under the same file descriptor. Client memory is refused: copied.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/udmabuf.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define UDMABUF_PATH "/dev/udmabuf"
#define UDMABUF_MAJOR 10
#define UDMABUF_MINOR 125
#define MAX_TRACKED 64

static _Atomic int tracked[MAX_TRACKED];
static atomic_flag init_done = ATOMIC_FLAG_INIT;

static void track_init(void)
{
    if (!atomic_flag_test_and_set(&init_done))
        for (int i = 0; i < MAX_TRACKED; i++)
            atomic_store(&tracked[i], -1);
}

static int is_fake(int fd)
{
    track_init();
    if (fd < 0)
        return 0;
    for (int i = 0; i < MAX_TRACKED; i++)
        if (atomic_load(&tracked[i]) == fd)
            return 1;
    return 0;
}

static void forget(int fd)
{
    for (int i = 0; i < MAX_TRACKED; i++) {
        int expected = fd;
        atomic_compare_exchange_strong(&tracked[i], &expected, -1);
    }
}

static int open_fake(int flags)
{
    track_init();
    int fd = memfd_create("archdroid-udmabuf", (flags & O_CLOEXEC) ? MFD_CLOEXEC : 0);
    if (fd < 0)
        return fd;
    for (int i = 0; i < MAX_TRACKED; i++) {
        int expected = -1;
        if (atomic_compare_exchange_strong(&tracked[i], &expected, fd))
            return fd;
    }
    close(fd);
    errno = EMFILE;
    return -1;
}

static int is_udmabuf_path(const char *path)
{
    return path && strcmp(path, UDMABUF_PATH) == 0;
}

#define REAL(name) static __typeof__(name) *real_##name; \
    if (!real_##name) real_##name = (__typeof__(name) *)dlsym(RTLD_NEXT, #name)

int open(const char *path, int flags, ...)
{
    if (is_udmabuf_path(path))
        return open_fake(flags);
    va_list ap;
    va_start(ap, flags);
    mode_t mode = (flags & (O_CREAT | O_TMPFILE)) ? va_arg(ap, mode_t) : 0;
    va_end(ap);
    REAL(open);
    return real_open(path, flags, mode);
}

int open64(const char *path, int flags, ...)
{
    if (is_udmabuf_path(path))
        return open_fake(flags);
    va_list ap;
    va_start(ap, flags);
    mode_t mode = (flags & (O_CREAT | O_TMPFILE)) ? va_arg(ap, mode_t) : 0;
    va_end(ap);
    REAL(open64);
    return real_open64(path, flags, mode);
}

int openat(int dirfd, const char *path, int flags, ...)
{
    if (is_udmabuf_path(path))
        return open_fake(flags);
    va_list ap;
    va_start(ap, flags);
    mode_t mode = (flags & (O_CREAT | O_TMPFILE)) ? va_arg(ap, mode_t) : 0;
    va_end(ap);
    REAL(openat);
    return real_openat(dirfd, path, flags, mode);
}

int openat64(int dirfd, const char *path, int flags, ...)
{
    if (is_udmabuf_path(path))
        return open_fake(flags);
    va_list ap;
    va_start(ap, flags);
    mode_t mode = (flags & (O_CREAT | O_TMPFILE)) ? va_arg(ap, mode_t) : 0;
    va_end(ap);
    REAL(openat64);
    return real_openat64(dirfd, path, flags, mode);
}

int __open_2(const char *path, int flags)
{
    if (is_udmabuf_path(path))
        return open_fake(flags);
    REAL(__open_2);
    return real___open_2(path, flags);
}

int __open64_2(const char *path, int flags)
{
    if (is_udmabuf_path(path))
        return open_fake(flags);
    REAL(__open64_2);
    return real___open64_2(path, flags);
}

static void fake_stat(struct stat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_mode = S_IFCHR | 0600;
    st->st_rdev = makedev(UDMABUF_MAJOR, UDMABUF_MINOR);
    st->st_nlink = 1;
    st->st_blksize = 4096;
}

int fstat(int fd, struct stat *st)
{
    if (is_fake(fd)) {
        fake_stat(st);
        return 0;
    }
    REAL(fstat);
    return real_fstat(fd, st);
}

int fstat64(int fd, struct stat64 *st)
{
    if (is_fake(fd)) {
        fake_stat((struct stat *)st);
        return 0;
    }
    REAL(fstat64);
    return real_fstat64(fd, st);
}

int stat(const char *path, struct stat *st)
{
    if (is_udmabuf_path(path)) {
        fake_stat(st);
        return 0;
    }
    REAL(stat);
    return real_stat(path, st);
}

static int gpu_buffers(void);
static void forget_own(int fd);

int close(int fd)
{
    if (is_fake(fd))
        forget(fd);
    if (gpu_buffers())
        forget_own(fd);
    REAL(close);
    return real_close(fd);
}

// ---------------------------------------------------------------- GPU buffers

static _Atomic int own[MAX_TRACKED]; // KWin's allocations in progress: fd + 1, 0 = free slot

static int gpu_buffers(void)
{
    static int enabled = -1; // read once: kwin-hooks removes the variable for KWin's children
    if (enabled < 0) {
        const char *value = getenv("ARCHDROID_GPU_BUFFERS");
        enabled = value && *value == '1';
    }
    return enabled;
}

__attribute__((constructor)) static void read_settings(void)
{
    gpu_buffers();
}

static int is_own(int fd)
{
    for (int i = 0; i < MAX_TRACKED; i++)
        if (fd >= 0 && atomic_load(&own[i]) == fd + 1)
            return 1;
    return 0;
}

static void forget_own(int fd)
{
    for (int i = 0; i < MAX_TRACKED; i++) {
        int expected = fd + 1;
        atomic_compare_exchange_strong(&own[i], &expected, 0);
    }
}

int memfd_create(const char *name, unsigned int flags)
{
    REAL(memfd_create);
    int fd = real_memfd_create(name, flags);
    if (fd >= 0 && gpu_buffers() && !strcmp(name, "udmabuf"))
        for (int i = 0; i < MAX_TRACKED; i++) {
            int expected = 0;
            if (atomic_compare_exchange_strong(&own[i], &expected, fd + 1))
                break;
        }
    return fd;
}

int ftruncate(int fd, off_t size)
{
    REAL(ftruncate);
    if (!is_own(fd))
        return real_ftruncate(fd, size);
    int heap = open("/dev/dma_heap/system", O_RDONLY | O_CLOEXEC);
    if (heap < 0)
        return -1;
    struct dma_heap_allocation_data data = {.len = (size_t)size, .fd_flags = O_RDWR | O_CLOEXEC};
    REAL(ioctl);
    int result = real_ioctl(heap, DMA_HEAP_IOCTL_ALLOC, &data);
    int saved = errno;
    REAL(close);
    real_close(heap);
    if (result == 0) {
        result = dup3((int)data.fd, fd, O_CLOEXEC) < 0 ? -1 : 0;
        saved = errno;
        real_close((int)data.fd);
    }
    errno = saved;
    return result;
}

int fcntl(int fd, int command, ...)
{
    va_list ap;
    va_start(ap, command);
    long arg = va_arg(ap, long);
    va_end(ap);
    if (command == F_ADD_SEALS && is_own(fd))
        return 0; // a dma-buf cannot shrink
    REAL(fcntl);
    return real_fcntl(fd, command, arg);
}

static int fake_create(struct udmabuf_create *create)
{
    if (gpu_buffers() && !is_own((int)create->memfd)) {
        errno = EINVAL;
        return -1;
    }
    if (create->offset != 0) {
        errno = EINVAL;
        return -1;
    }
    struct stat st;
    REAL(fstat);
    if (real_fstat((int)create->memfd, &st) != 0)
        return -1;
    if ((off_t)create->size > st.st_size) {
        errno = EINVAL;
        return -1;
    }
    int cmd = (create->flags & UDMABUF_FLAGS_CLOEXEC) ? F_DUPFD_CLOEXEC : F_DUPFD;
    return fcntl((int)create->memfd, cmd, 0);
}

int ioctl(int fd, unsigned long request, ...)
{
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    if (is_fake(fd)) {
        if (request == UDMABUF_CREATE)
            return fake_create(arg);
        errno = ENOTTY;
        return -1;
    }
    REAL(ioctl);
    int ret = real_ioctl(fd, request, arg);
    if (ret < 0 && request == DMA_BUF_IOCTL_SYNC && (errno == ENOTTY || errno == EINVAL))
        return 0;
    return ret;
}
