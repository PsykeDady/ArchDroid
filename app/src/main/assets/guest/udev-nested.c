#define _GNU_SOURCE
#include <stdlib.h>
#include <dlfcn.h>
#include <errno.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <stdio.h>
/* Nested-only fallback. Preserve native udev whenever its monitor works. */
/* Every udev_monitor_* entry point must know the fake monitor: a program calling one that
 * is not wrapped here hands &marker to libudev and crashes (wireplumber, browsers). */
/* The real function: RTLD_NEXT finds nothing when libudev was dlopen()ed RTLD_LOCAL after us
 * (PipeWire's ALSA plugin, Chromium), so fall back to the already loaded libudev itself. */
static void *real_udev(const char *name) {
    void *f=dlsym(RTLD_NEXT,name);
    if(!f) {
        void *lib=dlopen("libudev.so.1",RTLD_LAZY|RTLD_NOLOAD);
        if(lib) f=dlsym(lib,name);
    }
    return f;
}
static char marker;
static int fd = -1;
static void *marker_udev;
void *udev_monitor_new_from_netlink(void *u, const char *name) {
    void *(*real)(void *,const char *)=real_udev("udev_monitor_new_from_netlink");
    void *m=real?real(u,name):NULL;
    if(m) return m;
    marker_udev=u;
    if(fd<0) fd=eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC);
    if(fd<0) return NULL;
    fputs("ArchDroid: udev monitor unavailable; nested-only inactive monitor\n",stderr);
    return &marker;
}
int udev_monitor_get_fd(void *m) {
    if(m==&marker) return fd;
    int (*real)(void *)=real_udev("udev_monitor_get_fd"); return real(m);
}
int udev_monitor_filter_add_match_subsystem_devtype(void *m,const char *s,const char *t) {
    if(m==&marker) return 0;
    int (*real)(void *,const char *,const char *)=real_udev("udev_monitor_filter_add_match_subsystem_devtype"); return real(m,s,t);
}
int udev_monitor_enable_receiving(void *m) {
    if(m==&marker) return 0;
    int (*real)(void *)=real_udev("udev_monitor_enable_receiving"); return real(m);
}
void *udev_monitor_receive_device(void *m) {
    if(m==&marker) {errno=EAGAIN; return NULL;}
    void *(*real)(void *)=real_udev("udev_monitor_receive_device"); return real(m);
}
void *udev_monitor_unref(void *m) {
    if(m==&marker) return NULL;
    void *(*real)(void *)=real_udev("udev_monitor_unref"); return real(m);
}
void *udev_monitor_ref(void *m) {
    if(m==&marker) return m;
    void *(*real)(void *)=real_udev("udev_monitor_ref"); return real(m);
}
void *udev_monitor_get_udev(void *m) {
    if(m==&marker) return marker_udev;
    void *(*real)(void *)=real_udev("udev_monitor_get_udev"); return real(m);
}
int udev_monitor_filter_add_match_tag(void *m,const char *tag) {
    if(m==&marker) return 0;
    int (*real)(void *,const char *)=real_udev("udev_monitor_filter_add_match_tag"); return real(m,tag);
}
int udev_monitor_filter_update(void *m) {
    if(m==&marker) return 0;
    int (*real)(void *)=real_udev("udev_monitor_filter_update"); return real(m);
}
int udev_monitor_filter_remove(void *m) {
    if(m==&marker) return 0;
    int (*real)(void *)=real_udev("udev_monitor_filter_remove"); return real(m);
}
int udev_monitor_set_receive_buffer_size(void *m,int size) {
    if(m==&marker) return 0;
    int (*real)(void *,int)=real_udev("udev_monitor_set_receive_buffer_size"); return real(m,size);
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

/* PipeWire tells Flatpak clients apart by opening /proc/PID/root. Under PRoot that fails with
 * ENOENT, which PipeWire takes for a sandboxed client: every client (wireplumber included)
 * becomes a read-only "flatpak" one and nothing gets linked. EACCES is its documented
 * "not sandboxed" answer (the SELinux case), so report that for exactly this path. */
#include <string.h>
static int proc_root(const char *p) {
    if (!p || strncmp(p, "/proc/", 6)) return 0;
    p += 6;
    if (*p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') p++;
    return !strcmp(p, "/root") || !strcmp(p, "/root/");
}
#define OPENAT_WRAPPER(NAME) \
int NAME(int dirfd, const char *path, int flags, ...) { \
    mode_t mode=0; if(flags & (O_CREAT|O_TMPFILE)) { va_list ap; va_start(ap,flags); mode=va_arg(ap,int); va_end(ap); } \
    int (*real)(int,const char *,int,...)=dlsym(RTLD_NEXT,#NAME); \
    int r=real(dirfd,path,flags,mode); \
    if(r<0 && errno==ENOENT && proc_root(path)) errno=EACCES; \
    return r; \
}
OPENAT_WRAPPER(openat)
OPENAT_WRAPPER(openat64)

/* The session draws Qt Quick on the CPU (QT_QUICK_BACKEND=software, session.sh). Spectacle's image
 * view needs OpenGL: with the software renderer its preview stays white. Done here, in the library
 * every session program loads, because Spectacle starts by absolute path (menu, Print key, D-Bus)
 * and KWin grants it screenshots by that path: a wrapper would be skipped or refused. */
__attribute__((constructor)) static void archdroid_qt_quick(void)
{
    if (!strcmp(program_invocation_short_name, "spectacle"))
        unsetenv("QT_QUICK_BACKEND");
}
