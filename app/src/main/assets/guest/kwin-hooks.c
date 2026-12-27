// ArchDroid: hooks preloaded into kwin_wayland (and inherited by Xwayland).
//
// 1. Frame completeness. KWin's nested Wayland backend ends a frame with glFlush()
//    and relies on implicit dma-buf fences so the host waits for the GPU. Our
//    "dma-bufs" are memfds (udmabuf-shim) and llvmpipe rasterizes on worker threads,
//    so archdroid-display could copy a buffer that is still being drawn (glitches,
//    mostly while windows move). Every wl_surface.commit sent by this process is
//    preceded by glFinish() on the current context: the buffer is complete before
//    the host sees it. No current context = no-op.
// 2. Desktop scale from Plasma's display settings (kscreen). The nested output
//    ignores the scale in kde_output_configuration_v2 (it follows the host's
//    fractional scale). The scale request is recorded and, on apply, forwarded as
//    "scale S" to archdroid-display's control socket (ARCHDROID_CONTROL_SOCKET),
//    which changes the host scale; KWin follows it at the next configure.
//    The nested output also never updates the scale it reports to kscreen
//    (kde_output_device_v2.scale = its unused "scale setting", always 1): that event
//    is rewritten with the host's scale (ARCHDROID_SCALE_FILE, kept by
//    archdroid-display), and resent with "done" after a change from the settings.
//
// The wrapped request table must also pass KWin's wl_resource_instance_of() checks.
// libwayland calls wl_proxy_marshal_array_flags / wl_resource_post_event_array
// through the GOT (checked with readelf on the guest), so LD_PRELOAD reaches the
// internal calls too. Nothing here links libwayland: symbols come from RTLD_NEXT.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <locale.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <wayland-server-core.h> // types only: functions come from dlsym

struct wl_proxy;
typedef wl_resource_destroy_func_t destroy_func_t;

// Leading member of wl_proxy and wl_resource in every libwayland release.
struct object_head {
    const struct wl_interface *interface;
    const void *implementation;
    uint32_t id;
};

static const char *interface_name(const void *object)
{
    const struct wl_interface *iface = object ? ((const struct object_head *)object)->interface : NULL;
    return iface ? iface->name : NULL;
}

// ---------------------------------------------------------------- glFinish before commit

#define WL_SURFACE_COMMIT 6

static void (*gl_finish)(void);

static void finish_rendering(void)
{
    if (!gl_finish) {
        static const char *libs[] = {"libGLESv2.so.2", "libOpenGL.so.0", "libGL.so.1"};
        for (size_t i = 0; i < sizeof(libs) / sizeof(*libs) && !gl_finish; i++) {
            void *handle = dlopen(libs[i], RTLD_LAZY | RTLD_NOLOAD);
            if (handle)
                gl_finish = (void (*)(void))dlsym(handle, "glFinish");
        }
        if (!gl_finish)
            return; // no GL loaded yet: nothing can be rendering
    }
    gl_finish();
}

struct wl_proxy *wl_proxy_marshal_array_flags(struct wl_proxy *proxy, uint32_t opcode, const struct wl_interface *interface,
                                              uint32_t version, uint32_t flags, union wl_argument *args)
{
    static struct wl_proxy *(*real)(struct wl_proxy *, uint32_t, const struct wl_interface *, uint32_t, uint32_t,
                                    union wl_argument *);
    if (!real)
        real = dlsym(RTLD_NEXT, "wl_proxy_marshal_array_flags");
    if (opcode == WL_SURFACE_COMMIT) {
        const char *name = interface_name(proxy);
        if (name && !strcmp(name, "wl_surface")) {
            finish_rendering();
            // KWin's OpenGL is running: its private GPU settings must not reach its children.
            static atomic_flag cleaned = ATOMIC_FLAG_INIT;
            if (gl_finish && getenv("ARCHDROID_GPU_BUFFERS") && !atomic_flag_test_and_set(&cleaned)) {
                unsetenv("GALLIUM_DRIVER");
                unsetenv("ARCHDROID_GPU_BUFFERS");
            }
        }
    }
    return real(proxy, opcode, interface, version, flags, args);
}

// ---------------------------------------------------------------- kscreen scale

#define CONFIG_SCALE 4
#define CONFIG_APPLY 5
#define MAX_METHODS 64

#define DEVICE_DONE 3
#define DEVICE_SCALE 4
#define MAX_DEVICES 32

typedef void (*post_func_t)(struct wl_resource *, uint32_t, union wl_argument *);

static post_func_t real_post(void)
{
    static post_func_t real;
    if (!real)
        real = (post_func_t)dlsym(RTLD_NEXT, "wl_resource_post_event_array");
    return real;
}

// Same rule as archdroid-display's set_scale().
static double host_rounding(double scale)
{
    if (!(scale >= 1.0))
        scale = 1.0;
    if (scale > 3.0)
        scale = 3.0;
    return (double)(long)(scale * 120 + 0.5) / 120;
}

// Qt sets the user's locale: files and sockets need "." decimals (Italian would use ",").
static locale_t c_numbers(void)
{
    static locale_t c;
    if (!c)
        c = newlocale(LC_ALL_MASK, "C", (locale_t)0);
    return uselocale(c); // c == 0 only queries
}

static double host_scale(void)
{
    const char *path = getenv("ARCHDROID_SCALE_FILE");
    FILE *file = path && *path ? fopen(path, "re") : NULL;
    double scale = 0;
    if (file) {
        locale_t previous = c_numbers();
        if (fscanf(file, "%lf", &scale) != 1)
            scale = 0;
        uselocale(previous);
        fclose(file);
    }
    return scale >= 1.0 && scale <= 3.0 ? scale : 0;
}

// kde_output_device_v2 resources, to resend the scale after a change.
static struct device {
    struct wl_resource *resource;
    struct wl_listener destroyed;
} devices[MAX_DEVICES];

static void device_destroyed(struct wl_listener *listener, void *data)
{
    (void)data;
    struct device *device = wl_container_of(listener, device, destroyed);
    device->resource = NULL;
}

static void track_device(struct wl_resource *resource)
{
    static void (*add_listener)(struct wl_resource *, struct wl_listener *);
    if (!add_listener)
        add_listener = dlsym(RTLD_DEFAULT, "wl_resource_add_destroy_listener");
    for (int i = 0; add_listener && i < MAX_DEVICES; i++) {
        if (!devices[i].resource) {
            devices[i].resource = resource;
            devices[i].destroyed.notify = device_destroyed;
            add_listener(resource, &devices[i].destroyed);
            return;
        }
    }
}

void wl_resource_post_event_array(struct wl_resource *resource, uint32_t opcode, union wl_argument *args)
{
    if (opcode == DEVICE_SCALE && args) {
        const char *name = interface_name(resource);
        double scale;
        if (name && !strcmp(name, "kde_output_device_v2") && (scale = host_scale()) > 0)
            args[0].f = wl_fixed_from_double(scale);
    }
    real_post()(resource, opcode, args);
}

static void announce_scale(double scale)
{
    union wl_argument args[1] = {{.f = wl_fixed_from_double(scale)}};
    for (int i = 0; i < MAX_DEVICES; i++) {
        if (devices[i].resource) {
            real_post()(devices[i].resource, DEVICE_SCALE, args);
            real_post()(devices[i].resource, DEVICE_DONE, NULL);
        }
    }
}

typedef void (*scale_func_t)(struct wl_client *, struct wl_resource *, struct wl_resource *, wl_fixed_t);
typedef void (*apply_func_t)(struct wl_client *, struct wl_resource *);

static const void *config_original;
static void *config_wrapped[MAX_METHODS];
static double requested_scale; // 0 = none since the last apply

static void notify_host(double scale)
{
    const char *path = getenv("ARCHDROID_CONTROL_SOCKET");
    if (!path || !*path)
        return;
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    if (strlen(path) >= sizeof(addr.sun_path))
        return;
    strcpy(addr.sun_path, path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return;
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
        char line[64];
        locale_t previous = c_numbers();
        int n = snprintf(line, sizeof(line), "scale %.4f\n", scale);
        uselocale(previous);
        if (send(fd, line, (size_t)n, MSG_NOSIGNAL) != n)
            fprintf(stderr, "ArchDroid: cannot send the desktop scale to archdroid-display\n");
        else
            fprintf(stderr, "ArchDroid: desktop scale %.4f requested by the display settings\n", scale);
    }
    close(fd);
}

static void config_scale(struct wl_client *client, struct wl_resource *resource, struct wl_resource *device, wl_fixed_t scale)
{
    requested_scale = wl_fixed_to_double(scale);
    ((scale_func_t)((void *const *)config_original)[CONFIG_SCALE])(client, resource, device, scale);
}

static void config_apply(struct wl_client *client, struct wl_resource *resource)
{
    double scale = requested_scale;
    requested_scale = 0;
    ((apply_func_t)((void *const *)config_original)[CONFIG_APPLY])(client, resource);
    if (scale > 0) {
        notify_host(scale);
        announce_scale(host_rounding(scale));
    }
}

// qtwaylandscanner's Resource::fromResource() checks the implementation pointer with
// wl_resource_instance_of(): the wrapped table must pass as KWin's own.
int wl_resource_instance_of(struct wl_resource *resource, const struct wl_interface *interface,
                            const void *implementation)
{
    static int (*real)(struct wl_resource *, const struct wl_interface *, const void *);
    if (!real)
        real = dlsym(RTLD_NEXT, "wl_resource_instance_of");
    if (config_original && implementation == config_original
        && resource && ((const struct object_head *)resource)->implementation == (const void *)config_wrapped)
        implementation = config_wrapped;
    return real(resource, interface, implementation);
}

void wl_resource_set_implementation(struct wl_resource *resource, const void *implementation, void *data,
                                    destroy_func_t destroy)
{
    static void (*real)(struct wl_resource *, const void *, void *, destroy_func_t);
    if (!real)
        real = dlsym(RTLD_NEXT, "wl_resource_set_implementation");
    const char *name = interface_name(resource);
    if (name && !strcmp(name, "kde_output_device_v2"))
        track_device(resource);
    if (implementation && name && !strcmp(name, "kde_output_configuration_v2")) {
        const struct wl_interface *iface = ((const struct object_head *)resource)->interface;
        int count = iface->method_count;
        if (count > CONFIG_APPLY && count <= MAX_METHODS
            && (!config_original || config_original == implementation)) {
            if (!config_original) {
                memcpy(config_wrapped, implementation, (size_t)count * sizeof(void *));
                config_wrapped[CONFIG_SCALE] = (void *)config_scale;
                config_wrapped[CONFIG_APPLY] = (void *)config_apply;
                config_original = implementation;
            }
            implementation = config_wrapped;
        }
    }
    real(resource, implementation, data, destroy);
}

/* KWin starts programs itself (global shortcuts, Xwayland): they inherited this library and
 * udmabuf-shim through LD_PRELOAD, and a Vulkan client (vkmark) crashed in it. The dynamic
 * loader has already read LD_PRELOAD for kwin, so hand children the session's preload instead;
 * the Xwayland wrapper session.sh puts first in kwin's PATH restores the full set for it. */
__attribute__((constructor)) static void archdroid_child_preload(void)
{
    const char *child = getenv("ARCHDROID_CHILD_PRELOAD");
    if (child)
        setenv("LD_PRELOAD", child, 1);
}
