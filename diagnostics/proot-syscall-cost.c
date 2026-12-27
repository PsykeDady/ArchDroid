// ns per call for syscalls PRoot may trap. Run with and without `-k` (kompat): see docs/x86-gaming-report.md.
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/futex.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
    struct timespec t;
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e9 + t.tv_nsec;
}

#define BENCH(name, expr) do { \
    double best = 1e18; \
    for (int r = 0; r < 5; r++) { \
        double start = now(); \
        for (int i = 0; i < 2000; i++) { expr; } \
        double each = (now() - start) / 2000; \
        if (each < best) best = each; \
    } \
    printf("%-14s %8.0f ns\n", name, best); \
} while (0)

int main(void)
{
    int word = 0, n, fd = open("/etc/hosts", O_RDONLY);
    struct stat st;
    struct timespec t;
    BENCH("getppid", syscall(SYS_getppid));
    BENCH("futex wake", syscall(SYS_futex, &word, FUTEX_WAKE_PRIVATE, 1, NULL, NULL, 0));
    BENCH("fcntl", fcntl(fd, F_GETFL));
    BENCH("fstat", fstat(fd, &st));
    BENCH("ioctl", ioctl(fd, FIONREAD, &n));
    BENCH("clock_gettime", clock_gettime(CLOCK_MONOTONIC, &t));
    BENCH("stat path", stat("/etc/hosts", &st));
    return 0;
}
