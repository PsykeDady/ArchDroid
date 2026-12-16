#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <stdio.h>
/* Nested-only fallback. Preserve native udev whenever its monitor works. */
static char marker;
static int fd = -1;
void *udev_monitor_new_from_netlink(void *u, const char *name) {
    void *(*real)(void *,const char *)=dlsym(RTLD_NEXT,"udev_monitor_new_from_netlink");
    void *m=real(u,name);
    if(m) return m;
    if(fd<0) fd=eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC);
    if(fd<0) return NULL;
    fputs("ArchDroid: udev monitor unavailable; nested-only inactive monitor\n",stderr);
    return &marker;
}
int udev_monitor_get_fd(void *m) {
    if(m==&marker) return fd;
    int (*real)(void *)=dlsym(RTLD_NEXT,"udev_monitor_get_fd"); return real(m);
}
int udev_monitor_filter_add_match_subsystem_devtype(void *m,const char *s,const char *t) {
    if(m==&marker) return 0;
    int (*real)(void *,const char *,const char *)=dlsym(RTLD_NEXT,"udev_monitor_filter_add_match_subsystem_devtype"); return real(m,s,t);
}
int udev_monitor_enable_receiving(void *m) {
    if(m==&marker) return 0;
    int (*real)(void *)=dlsym(RTLD_NEXT,"udev_monitor_enable_receiving"); return real(m);
}
void *udev_monitor_receive_device(void *m) {
    if(m==&marker) {errno=EAGAIN; return NULL;}
    void *(*real)(void *)=dlsym(RTLD_NEXT,"udev_monitor_receive_device"); return real(m);
}
void *udev_monitor_unref(void *m) {
    if(m==&marker) return NULL;
    void *(*real)(void *)=dlsym(RTLD_NEXT,"udev_monitor_unref"); return real(m);
}
/* Android denies materializing unnamed temporary files with linkat.
 * Advertise unsupported so Qt uses its named temporary-file fallback. */
#include <fcntl.h>
#include <stdarg.h>
#define OPEN_WRAPPER(NAME) \
int NAME(const char *path, int flags, ...) { \
    if ((flags & O_TMPFILE)==O_TMPFILE) { errno=EOPNOTSUPP; return -1; } \
    mode_t mode=0; if(flags & O_CREAT) { va_list ap; va_start(ap,flags); mode=va_arg(ap,int); va_end(ap); } \
    int (*real)(const char *,int,...)=dlsym(RTLD_NEXT,#NAME); return real(path,flags,mode); \
}
OPEN_WRAPPER(open)
OPEN_WRAPPER(open64)
