// ArchDroid: preloaded into Valve's Steam client only (steam-launch.sh).
//
// 1. PRoot works by ptrace, so /proc/PID/status always names a tracer. The client takes that for
//    a debugger and stops in a breakpoint on its first internal warning. Reads of the status file
//    get a copy that says "TracerPid: 0"; everything else goes to libc unchanged.
// 2. Android's system call filter refuses get_robust_list to apps, and the client then crashes on
//    purpose ("futex robust_list not initialized by pthreads"). glibc has the list all the same.
//    (Not reproducible through "adb run-as": those processes are not filtered.)
// 3. The client's browser (steamwebhelper) asks libpci for the graphics card. Android hides the PCI
//    list and libpci then ends the whole process with exit(1). Without the library the browser
//    goes on, so it is reported as missing.
// 4. The client asks lsof which process opened a local connection; Android denies lsof the list.
//    steam-lsof (same directory) finds the true answer in another way.
// 5. Client bug: the first game that needs Proton adds Proton to a growing list while a pointer to
//    the list's old place is still in use. The late write (one zero byte) then lands in memory that
//    was given back, and the client aborts ("corrupted double-linked list"). realloc therefore
//    keeps the old copies of small blocks for a while. Only in the client's own process.
// 6. Games run inside Valve's container, which needs namespaces Android denies. When the container's
//    entry point is started, steam-run.sh runs instead and starts the game (Proton) directly.
//
// 6 (Proton works without the container) and 2 were learned from DroidDeck
// (https://github.com/Droid-Deck/DroidDeck); own code.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <malloc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

static int is_status(const char *path)
{
    if (!path || strncmp(path, "/proc/", 6))
        return 0;
    path += 6;
    if (!strncmp(path, "self/", 5))
        path += 5;
    else if (*path >= '1' && *path <= '9') {
        path += strspn(path, "0123456789");
        if (*path++ != '/')
            return 0;
    } else
        return 0;
    return !strcmp(path, "status");
}

// A read-only copy of the status file without the tracer, or -1 (the caller opens the original).
static int untraced_copy(const char *path, int cloexec)
{
    static int (*real_open)(const char *, int, ...);
    if (!real_open)
        real_open = dlsym(RTLD_NEXT, "open");
    int in = real_open ? real_open(path, O_RDONLY | O_CLOEXEC) : -1;
    if (in < 0)
        return -1;
    char text[16384];
    size_t used = 0;
    ssize_t n;
    while (used < sizeof(text) - 1 && (n = read(in, text + used, sizeof(text) - 1 - used)) > 0)
        used += (size_t)n;
    close(in);
    text[used] = 0;
    char *field = strstr(text, "\nTracerPid:\t");
    if (!field)
        return -1;
    field += strlen("\nTracerPid:\t");
    size_t digits = strspn(field, "0123456789");
    if (!digits)
        return -1;
    *field = '0';
    memmove(field + 1, field + digits, used - (size_t)(field - text) - digits + 1);
    used -= digits - 1;
    // Opened again read-only: the browser hands this file to its child processes and stops in a
    // breakpoint when it is writable. (PRoot cannot reopen a memfd through /proc/self/fd.)
    char name[] = "/tmp/.archdroid-status-XXXXXX";
    int file = mkostemp(name, O_CLOEXEC);
    if (file < 0)
        return -1;
    int out = -1;
    if (write(file, text, used) == (ssize_t)used)
        out = real_open(name, O_RDONLY | cloexec);
    unlink(name);
    close(file);
    return out;
}

#define OPEN(name) \
    int name(const char *path, int flags, ...) \
    { \
        static int (*real)(const char *, int, ...); \
        if (!real) \
            real = dlsym(RTLD_NEXT, #name); \
        va_list args; \
        va_start(args, flags); \
        mode_t mode = flags & (O_CREAT | __O_TMPFILE) ? va_arg(args, mode_t) : 0; \
        va_end(args); \
        int fd = (flags & O_ACCMODE) == O_RDONLY && is_status(path) ? untraced_copy(path, flags & O_CLOEXEC) : -1; \
        return fd >= 0 ? fd : real(path, flags, mode); \
    }
OPEN(open)
OPEN(open64)

#define FOPEN(name) \
    FILE *name(const char *path, const char *mode) \
    { \
        static FILE *(*real)(const char *, const char *); \
        if (!real) \
            real = dlsym(RTLD_NEXT, #name); \
        int fd = mode && mode[0] == 'r' && !strchr(mode, '+') && is_status(path) ? untraced_copy(path, 1) : -1; \
        FILE *file = fd >= 0 ? fdopen(fd, "r") : NULL; \
        if (file) \
            return file; \
        if (fd >= 0) \
            close(fd); \
        return real(path, mode); \
    }
FOPEN(fopen)
FOPEN(fopen64)

// A locked robust mutex is the first entry of its thread's list, so it points back to the head.
static struct robust_list_head *robust_head(void)
{
    pthread_mutexattr_t attr;
    pthread_mutex_t mutex;
    struct robust_list_head *head = NULL;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_setrobust(&attr, PTHREAD_MUTEX_ROBUST);
    if (!pthread_mutex_init(&mutex, &attr)) {
        if (!pthread_mutex_lock(&mutex)) {
            head = (struct robust_list_head *)mutex.__data.__list.__prev;
            pthread_mutex_unlock(&mutex);
        }
        pthread_mutex_destroy(&mutex);
    }
    pthread_mutexattr_destroy(&attr);
    return head;
}

long syscall(long number, ...)
{
    static long (*real)(long, ...);
    long a[6];
    va_list args;
    va_start(args, number);
    for (int i = 0; i < 6; i++)
        a[i] = va_arg(args, long);
    va_end(args);
    if (!real)
        real = dlsym(RTLD_NEXT, "syscall");
    long result = real(number, a[0], a[1], a[2], a[3], a[4], a[5]);
    if (number == SYS_get_robust_list && result < 0 && errno == ENOSYS && a[0] == 0) {
        struct robust_list_head *head = robust_head();
        if (head) {
            *(struct robust_list_head **)a[1] = head;
            *(size_t *)a[2] = sizeof(*head);
            return 0;
        }
        errno = ENOSYS;
    }
    return result;
}

static const char *replacement(const char *path, char *const argv[])
{
    const char *base = path ? strrchr(path, '/') : NULL;
    if (base && !strcmp(base, "/lsof") && argv[1] && argv[2] && argv[3] && !strcmp(argv[3], "upnR"))
        return "/usr/local/lib/archdroid/steam-lsof";
    if (base && !strcmp(base, "/_v2-entry-point") && strstr(path, "/SteamLinuxRuntime"))
        return "/usr/local/lib/archdroid/steam-run.sh";
    return path;
}

int execve(const char *path, char *const argv[], char *const envp[])
{
    static int (*real)(const char *, char *const[], char *const[]);
    if (!real)
        real = dlsym(RTLD_NEXT, "execve");
    return real(replacement(path, argv), argv, envp);
}

#define EXEC(name) \
    int name(const char *path, char *const argv[]) \
    { \
        static int (*real)(const char *, char *const[]); \
        if (!real) \
            real = dlsym(RTLD_NEXT, #name); \
        return real(replacement(path, argv), argv); \
    }
EXEC(execv)
EXEC(execvp)

void *dlopen(const char *name, int flags)
{
    static void *(*real)(const char *, int);
    if (!real)
        real = dlsym(RTLD_NEXT, "dlopen");
    if (name && !strncmp(name, "libpci.so", 9))
        name = "libpci-hidden-by-archdroid.so";
    return real(name, flags); // tail call: libc looks at the return address for the caller's RPATH
}

#define KEPT_BLOCKS 4096
#define KEPT_SIZE 4096
static int keep_old_blocks;

__attribute__((constructor)) static void find_program(void)
{
    keep_old_blocks = !strcmp(program_invocation_short_name, "steam");
}

void *realloc(void *old, size_t size)
{
    static void *(*real)(void *, size_t);
    static _Atomic(void *) kept[KEPT_BLOCKS];
    static _Atomic unsigned next;
    if (!real)
        real = dlsym(RTLD_NEXT, "realloc");
    size_t had;
    if (!keep_old_blocks || !old || !size || (had = malloc_usable_size(old)) > KEPT_SIZE || size <= had)
        return real(old, size);
    void *moved = malloc(size);
    if (!moved)
        return NULL;
    memcpy(moved, old, had);
    free(atomic_exchange(&kept[atomic_fetch_add(&next, 1) % KEPT_BLOCKS], old));
    return moved;
}
