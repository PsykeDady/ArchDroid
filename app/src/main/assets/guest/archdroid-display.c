// ArchDroid display host: a minimal Wayland compositor whose only client is the
// official kwin_wayland (>= 6.8) running with its nested Wayland backend.
//
//   Plasma clients -> kwin_wayland (llvmpipe, udmabuf-shim) -> THIS HOST -> Android app
//
// * Offers the globals KWin's Wayland backend requires (wl_compositor >= 4,
//   wl_subcompositor, xdg_wm_base, wp_viewporter, wp_single_pixel_buffer_manager_v1,
//   wl_seat, zwp_pointer_constraints_v1, wp_presentation), zwp_pointer_gestures_v1 (pinch) plus zwp_linux_dmabuf_v1 v4
//   whose main device is udmabuf (10:125), which makes KWin pick its software
//   render device, and wp_fractional_scale_manager_v1 for the desktop scale.
// * KWin presents with one opaque toplevel (single-pixel black buffer) and layer
//   subsurfaces carrying CPU-mappable "dma-bufs" (memfds, see udmabuf-shim.c).
//   On every toplevel commit the damaged area is composed into a frame file
//   (tightly packed RGBA, opaque) shared with the Android app.
// * Android side (DisplayView.java) talks over a Unix socket, one line per message:
//     app -> host: size W H | ack SEQ | touch down|move|up ID X Y | touch frame|cancel
//                  ptr move X Y | ptr button LINUX_CODE 0|1 | ptr axis DX DY | key EVDEV 0|1
//                  ptr pinch begin|end|cancel | ptr pinch SCALE DX DY   (touchpad, SCALE since begin)
//     host -> app: frame SEQ W H FILE   (FILE in the same directory as the socket)
//                  scale S              (scale changed: the app keeps it for next start)
//                  cursor none | cursor W H HOTX HOTY FILE   (premultiplied RGBA, device pixels:
//                  drawn by the app at the pointer, no new frame needed)
//     app -> host also: scale S         (live change; also on ARCHDROID_CONTROL_SOCKET)
//   Frames are flow controlled: the next frame is written only after the ack,
//   so the app never reads a file being written. Coordinates are device pixels.
// Environment: XDG_RUNTIME_DIR, ARCHDROID_HOST_DISPLAY (default archdroid-host),
// ARCHDROID_DISPLAY_SOCKET (default /tmp/archdroid-run/display.sock),
// ARCHDROID_SCALE (default 1), ARCHDROID_XKB_LAYOUT (default us).
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <xkbcommon/xkbcommon.h>

#include "fractional-scale-v1-protocol.h"
#include "linux-dmabuf-v1-protocol.h"
#include "pointer-constraints-unstable-v1-protocol.h"
#include "pointer-gestures-unstable-v1-protocol.h"
#include "presentation-time-protocol.h"
#include "single-pixel-buffer-v1-protocol.h"
#include "viewporter-protocol.h"
#include "xdg-shell-protocol.h"

#define FOURCC(a, b, c, d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define DRM_ARGB8888 FOURCC('A', 'R', '2', '4')
#define DRM_XRGB8888 FOURCC('X', 'R', '2', '4')
#define DRM_ABGR8888 FOURCC('A', 'B', '2', '4')
#define DRM_XBGR8888 FOURCC('X', 'B', '2', '4')
#define REFRESH_NSEC 16666666

static void logf_(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "archdroid-display: ");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

// ---------------------------------------------------------------- buffers

enum buffer_kind { BUFFER_DMABUF, BUFFER_PIXEL };

struct buffer {
    struct wl_resource *resource;
    enum buffer_kind kind;
    int fd;
    uint32_t offset, stride, format;
    int32_t width, height;
    void *map;
    size_t map_size;
    bool stale; // attached again: the GPU may have drawn since the last read
    uint8_t rgba[4];
};

static void buffer_destroy_request(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    wl_resource_destroy(resource);
}

static const struct wl_buffer_interface dmabuf_buffer_impl = {.destroy = buffer_destroy_request};
static const struct wl_buffer_interface pixel_buffer_impl = {.destroy = buffer_destroy_request};

static void buffer_resource_destroy(struct wl_resource *resource)
{
    struct buffer *buffer = wl_resource_get_user_data(resource);
    if (!buffer)
        return;
    if (buffer->map && buffer->map != MAP_FAILED)
        munmap(buffer->map, buffer->map_size);
    if (buffer->fd >= 0)
        close(buffer->fd);
    free(buffer);
}

// ARCHDROID_DMABUF_COHERENT=1 (session.sh, from gpu-probe): GPU writes need no cache maintenance,
// which costs 5-20 ms per frame.
static bool dmabuf_coherent;

struct pixels {
    const uint8_t *data;
    int32_t width, height, stride;
    bool bgra, alpha;
    bool solid;
    uint8_t rgba[4];
};

static bool buffer_pixels(struct wl_resource *resource, struct pixels *out)
{
    memset(out, 0, sizeof(*out));
    if (wl_resource_instance_of(resource, &wl_buffer_interface, &pixel_buffer_impl)) {
        struct buffer *b = wl_resource_get_user_data(resource);
        out->solid = true;
        out->width = out->height = 1;
        memcpy(out->rgba, b->rgba, 4);
        out->alpha = b->rgba[3] != 255;
        return true;
    }
    if (wl_resource_instance_of(resource, &wl_buffer_interface, &dmabuf_buffer_impl)) {
        struct buffer *b = wl_resource_get_user_data(resource);
        if (!b->map) {
            b->map_size = (size_t)b->offset + (size_t)b->stride * (size_t)b->height;
            b->map = mmap(NULL, b->map_size, PROT_READ, MAP_SHARED, b->fd, 0);
            if (b->map == MAP_FAILED)
                logf_("mmap of dma-buf fd failed: %s", strerror(errno));
        }
        if (b->map == MAP_FAILED)
            return false;
        if (b->stale && !dmabuf_coherent) { // drop old cache lines (real dma-bufs only; a memfd answers ENOTTY)
            struct dma_buf_sync sync = {.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ};
            ioctl(b->fd, DMA_BUF_IOCTL_SYNC, &sync);
            sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
            ioctl(b->fd, DMA_BUF_IOCTL_SYNC, &sync);
            b->stale = false;
        }
        out->data = (const uint8_t *)b->map + b->offset;
        out->width = b->width;
        out->height = b->height;
        out->stride = (int32_t)b->stride;
        out->bgra = b->format == DRM_ARGB8888 || b->format == DRM_XRGB8888;
        out->alpha = b->format == DRM_ARGB8888 || b->format == DRM_ABGR8888;
        return true;
    }
    struct wl_shm_buffer *shm = wl_shm_buffer_get(resource);
    if (shm) {
        uint32_t format = wl_shm_buffer_get_format(shm);
        if (format != WL_SHM_FORMAT_ARGB8888 && format != WL_SHM_FORMAT_XRGB8888 && format != WL_SHM_FORMAT_ABGR8888
            && format != WL_SHM_FORMAT_XBGR8888)
            return false;
        out->data = wl_shm_buffer_get_data(shm);
        out->width = wl_shm_buffer_get_width(shm);
        out->height = wl_shm_buffer_get_height(shm);
        out->stride = wl_shm_buffer_get_stride(shm);
        out->bgra = format == WL_SHM_FORMAT_ARGB8888 || format == WL_SHM_FORMAT_XRGB8888;
        out->alpha = format == WL_SHM_FORMAT_ARGB8888 || format == WL_SHM_FORMAT_ABGR8888;
        return true;
    }
    return false;
}

// A buffer reference that clears itself when the client destroys the buffer.
struct bufref {
    struct wl_resource *resource;
    struct wl_listener destroy;
};

static void bufref_destroyed(struct wl_listener *listener, void *data)
{
    (void)data;
    struct bufref *ref = wl_container_of(listener, ref, destroy);
    ref->resource = NULL;
    wl_list_remove(&ref->destroy.link);
    wl_list_init(&ref->destroy.link);
}

static void bufref_init(struct bufref *ref)
{
    ref->resource = NULL;
    ref->destroy.notify = bufref_destroyed;
    wl_list_init(&ref->destroy.link);
}

static void bufref_set(struct bufref *ref, struct wl_resource *resource)
{
    if (ref->resource == resource)
        return;
    wl_list_remove(&ref->destroy.link);
    wl_list_init(&ref->destroy.link);
    ref->resource = resource;
    if (resource)
        wl_resource_add_destroy_listener(resource, &ref->destroy);
}

// ---------------------------------------------------------------- state

struct rect {
    int32_t x, y, w, h;
};

enum role { ROLE_NONE, ROLE_TOPLEVEL, ROLE_SUBSURFACE };

struct surface {
    struct wl_resource *resource;
    enum role role;
    // pending (double-buffered) state
    struct bufref pending_buffer;
    bool pending_attach;
    bool pending_damage;              // whole surface
    struct rect pending_rect;         // buffer pixels (damage_buffer), bounding box; w = 0: none
    struct wl_list pending_frames;    // wl_callback resources
    struct wl_list pending_feedbacks; // wp_presentation_feedback resources
    bool pending_viewport_set;
    double pending_src[4];
    int32_t pending_dst[2];
    int32_t pending_x, pending_y;
    // current state
    struct bufref buffer;
    double src[4]; // x y w h, w < 0 = unset
    int32_t dst[2]; // w h, < 0 = unset
    int32_t x, y; // subsurface position in parent coordinates
    struct surface *parent;
    struct wl_list children; // stacking order, bottom first
    struct wl_list child_link;
    struct wl_resource *subsurface, *xdg_surface, *xdg_toplevel, *viewport;
    bool configured_once;
};

struct host {
    struct wl_display *display;
    struct wl_event_loop *loop;
    double scale;
    // output size in device pixels; 0 until the app reported it
    int32_t width, height;
    struct surface *toplevel;
    uint32_t configure_serial;
    struct wl_event_source *configure_timer;
    // seat
    struct wl_list pointers, keyboards, touches, pinches;
    bool pinching;
    char *keymap;
    size_t keymap_size;
    bool pointer_entered;
    struct surface *cursor; // set by KWin with wl_pointer.set_cursor; NULL = hidden
    int32_t cursor_x, cursor_y; // hot spot, logical
    uint32_t cursor_seq;
    // frame callbacks/feedbacks committed but not yet shown, and shown but not acknowledged
    struct wl_list pending_frames, pending_feedbacks, inflight_frames, inflight_feedbacks;
    struct wl_event_source *idle_timer;
    bool dirty;
    struct rect damage;
    // frame file
    char dir[256];
    char frame_name[64];
    uint8_t *canvas;
    size_t canvas_size;
    int32_t canvas_w, canvas_h;
    uint32_t generation, seq;
    // app connection
    int listen_fd, app_fd, control_fd;
    struct wl_event_source *listen_source, *app_source, *control_source;
    char inbuf[4096];
    size_t inlen;
    bool busy, need_full;
    struct wl_list fractional; // wp_fractional_scale_v1 resources
};

static struct host H;

static void unlink_resource(struct wl_resource *r)
{
    wl_list_remove(wl_resource_get_link(r));
}

static void compose_and_send(void);
static void schedule_idle(void);
static void send_cursor(void);

// ---------------------------------------------------------------- damage

static struct rect rect_union(struct rect a, struct rect b)
{
    if (b.w <= 0 || b.h <= 0)
        return a;
    if (a.w <= 0 || a.h <= 0)
        return b;
    int32_t x1 = a.x < b.x ? a.x : b.x;
    int32_t y1 = a.y < b.y ? a.y : b.y;
    int32_t x2 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
    int32_t y2 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
    return (struct rect){x1, y1, x2 - x1, y2 - y1};
}

static struct rect rect_intersect(struct rect a, struct rect b)
{
    int32_t x1 = a.x > b.x ? a.x : b.x;
    int32_t y1 = a.y > b.y ? a.y : b.y;
    int32_t x2 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int32_t y2 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return x2 > x1 && y2 > y1 ? (struct rect){x1, y1, x2 - x1, y2 - y1} : (struct rect){0, 0, 0, 0};
}

static void damage_add(struct rect r)
{
    H.damage = rect_union(H.damage, r);
}

static void damage_full(void)
{
    H.damage = (struct rect){0, 0, H.width, H.height};
}

// ---------------------------------------------------------------- composition

// Device-pixel rectangle covered by a surface, given its parent's device origin.
static bool surface_geometry(struct surface *s, int32_t ox, int32_t oy, struct rect *dst, struct pixels *px)
{
    if (!s->buffer.resource || !buffer_pixels(s->buffer.resource, px))
        return false;
    double lw, lh;
    if (s->dst[0] > 0) {
        lw = s->dst[0];
        lh = s->dst[1];
    } else if (s->src[2] > 0) {
        lw = s->src[2];
        lh = s->src[3];
    } else {
        lw = px->width;
        lh = px->height;
    }
    dst->x = ox + (int32_t)lround(s->x * H.scale);
    dst->y = oy + (int32_t)lround(s->y * H.scale);
    dst->w = (int32_t)lround(lw * H.scale);
    dst->h = (int32_t)lround(lh * H.scale);
    return dst->w > 0 && dst->h > 0;
}

static void blit(struct surface *s, struct pixels *px, struct rect dst, struct rect clip, bool bottom)
{
    int32_t x0 = dst.x > clip.x ? dst.x : clip.x;
    int32_t y0 = dst.y > clip.y ? dst.y : clip.y;
    int32_t x1 = dst.x + dst.w < clip.x + clip.w ? dst.x + dst.w : clip.x + clip.w;
    int32_t y1 = dst.y + dst.h < clip.y + clip.h ? dst.y + dst.h : clip.y + clip.h;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > H.canvas_w)
        x1 = H.canvas_w;
    if (y1 > H.canvas_h)
        y1 = H.canvas_h;
    if (x1 <= x0 || y1 <= y0)
        return;
    const int32_t cstride = H.canvas_w * 4;
    if (px->solid) {
        uint8_t c[4] = {px->rgba[0], px->rgba[1], px->rgba[2], 255};
        uint32_t value;
        memcpy(&value, c, 4);
        if (px->alpha && !bottom && px->rgba[3] == 0)
            return;
        for (int32_t y = y0; y < y1; y++) {
            uint32_t *row = (uint32_t *)(H.canvas + (size_t)y * cstride) + x0;
            for (int32_t x = x0; x < x1; x++)
                *row++ = value;
        }
        return;
    }
    double sx = 0, sy = 0, sw = px->width, sh = px->height;
    if (s->src[2] > 0) {
        sx = s->src[0];
        sy = s->src[1];
        sw = s->src[2];
        sh = s->src[3];
    }
    const bool identity = fabs(sw - dst.w) < 0.5 && fabs(sh - dst.h) < 0.5;
    const bool blend = px->alpha && !bottom;
    for (int32_t y = y0; y < y1; y++) {
        int32_t by = identity ? (int32_t)lround(sy) + (y - dst.y) : (int32_t)(sy + (y - dst.y + 0.5) * sh / dst.h);
        if (by < 0 || by >= px->height)
            continue;
        const uint8_t *srow = px->data + (size_t)by * px->stride;
        uint8_t *drow = H.canvas + (size_t)y * cstride;
        if (identity && !blend && !px->bgra) {
            int32_t bx = (int32_t)lround(sx) + (x0 - dst.x);
            int32_t n = x1 - x0;
            if (bx < 0 || bx + n > px->width)
                continue;
            const uint32_t *sp = (const uint32_t *)srow + bx;
            uint32_t *dp = (uint32_t *)drow + x0;
            for (int32_t i = 0; i < n; i++)
                dp[i] = sp[i] | 0xff000000u;
            continue;
        }
        for (int32_t x = x0; x < x1; x++) {
            int32_t bx = identity ? (int32_t)lround(sx) + (x - dst.x) : (int32_t)(sx + (x - dst.x + 0.5) * sw / dst.w);
            if (bx < 0 || bx >= px->width)
                continue;
            const uint8_t *sp = srow + (size_t)bx * 4;
            uint8_t r = px->bgra ? sp[2] : sp[0], g = sp[1], b = px->bgra ? sp[0] : sp[2];
            uint8_t *dp = drow + (size_t)x * 4;
            if (blend) {
                // premultiplied alpha over
                uint32_t a = sp[3], ia = 255 - a;
                dp[0] = (uint8_t)(r + (dp[0] * ia + 127) / 255);
                dp[1] = (uint8_t)(g + (dp[1] * ia + 127) / 255);
                dp[2] = (uint8_t)(b + (dp[2] * ia + 127) / 255);
            } else {
                dp[0] = r;
                dp[1] = g;
                dp[2] = b;
            }
            dp[3] = 255;
        }
    }
}

static void compose_tree(struct surface *s, int32_t ox, int32_t oy, struct rect clip, bool bottom)
{
    struct rect dst;
    struct pixels px;
    int32_t cx = ox + (int32_t)lround(s->x * H.scale), cy = oy + (int32_t)lround(s->y * H.scale);
    if (surface_geometry(s, ox, oy, &dst, &px))
        blit(s, &px, dst, clip, bottom);
    struct surface *child;
    wl_list_for_each (child, &s->children, child_link)
        compose_tree(child, cx, cy, clip, false);
}

static bool ensure_canvas(void)
{
    if (H.width <= 0 || H.height <= 0)
        return false;
    if (H.canvas && H.canvas_w == H.width && H.canvas_h == H.height)
        return true;
    if (H.canvas) {
        munmap(H.canvas, H.canvas_size);
        H.canvas = NULL;
        char old[512];
        snprintf(old, sizeof(old), "%s/%s", H.dir, H.frame_name);
        unlink(old); // the app keeps its own mapping until it switches files
    }
    // A new file per size: the app may still read the previous one.
    snprintf(H.frame_name, sizeof(H.frame_name), "display-%u.fb", ++H.generation);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", H.dir, H.frame_name);
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        logf_("cannot create %s: %s", path, strerror(errno));
        return false;
    }
    H.canvas_size = (size_t)H.width * H.height * 4;
    if (ftruncate(fd, (off_t)H.canvas_size) != 0) {
        logf_("ftruncate frame file: %s", strerror(errno));
        close(fd);
        return false;
    }
    H.canvas = mmap(NULL, H.canvas_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (H.canvas == MAP_FAILED) {
        H.canvas = NULL;
        logf_("mmap frame file: %s", strerror(errno));
        return false;
    }
    H.canvas_w = H.width;
    H.canvas_h = H.height;
    memset(H.canvas, 0, H.canvas_size);
    for (size_t i = 3; i < H.canvas_size; i += 4)
        H.canvas[i] = 255;
    damage_full();
    logf_("frame file %s %dx%d", H.frame_name, H.width, H.height);
    return true;
}

static void send_line(const char *fmt, ...)
{
    if (H.app_fd < 0)
        return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if (send(H.app_fd, line, (size_t)n, MSG_NOSIGNAL | MSG_DONTWAIT) != n)
        logf_("short write to app: %s", strerror(errno));
}

static void move_list(struct wl_list *to, struct wl_list *from)
{
    if (!wl_list_empty(from)) {
        wl_list_insert_list(to->prev, from);
        wl_list_init(from);
    }
}

static void fire_list(struct wl_list *frames, struct wl_list *feedbacks)
{
    uint32_t ms = now_ms();
    struct wl_resource *r, *tmp;
    wl_resource_for_each_safe (r, tmp, frames) {
        wl_callback_send_done(r, ms);
        wl_resource_destroy(r);
    }
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t sec = (uint64_t)ts.tv_sec;
    wl_resource_for_each_safe (r, tmp, feedbacks) {
        wp_presentation_feedback_send_presented(r, (uint32_t)(sec >> 32), (uint32_t)sec, (uint32_t)ts.tv_nsec, REFRESH_NSEC,
                                                0, H.seq, 0);
        wl_resource_destroy(r);
    }
}

static void compose_and_send(void)
{
    if (H.app_fd < 0 || H.busy || !H.toplevel || !ensure_canvas())
        return;
    if (H.need_full) {
        damage_full();
        H.need_full = false;
    }
    if (H.damage.w <= 0 || H.damage.h <= 0) {
        schedule_idle();
        return;
    }
    struct rect clip = H.damage;
    H.damage = (struct rect){0, 0, 0, 0};
    compose_tree(H.toplevel, 0, 0, clip, true);
    H.seq++;
    H.busy = true;
    move_list(&H.inflight_frames, &H.pending_frames);
    move_list(&H.inflight_feedbacks, &H.pending_feedbacks);
    send_line("frame %u %d %d %s\n", H.seq, H.canvas_w, H.canvas_h, H.frame_name);
}

// Without a visible app (or with nothing new to show) KWin still needs its frame
// callbacks; a slow timer keeps it alive without burning CPU.
static int idle_tick(void *data)
{
    (void)data;
    fire_list(&H.pending_frames, &H.pending_feedbacks);
    return 0;
}

static void schedule_idle(void)
{
    if (wl_list_empty(&H.pending_frames) && wl_list_empty(&H.pending_feedbacks))
        return;
    wl_event_source_timer_update(H.idle_timer, H.app_fd < 0 ? 250 : 16);
}

// ---------------------------------------------------------------- configure / scale

static void send_configure(void)
{
    struct surface *s = H.toplevel;
    if (!s || !s->xdg_toplevel || !s->xdg_surface)
        return;
    int32_t w = H.width > 0 ? (int32_t)lround(H.width / H.scale) : 0;
    int32_t h = H.height > 0 ? (int32_t)lround(H.height / H.scale) : 0;
    struct wl_array states;
    wl_array_init(&states);
    uint32_t *st;
    if ((st = wl_array_add(&states, sizeof(uint32_t))))
        *st = XDG_TOPLEVEL_STATE_ACTIVATED;
    if ((st = wl_array_add(&states, sizeof(uint32_t))))
        *st = XDG_TOPLEVEL_STATE_FULLSCREEN;
    xdg_toplevel_send_configure(s->xdg_toplevel, w, h, &states);
    wl_array_release(&states);
    xdg_surface_send_configure(s->xdg_surface, ++H.configure_serial);
    s->configured_once = true;
    logf_("configure %dx%d (logical, scale %.2f)", w, h, H.scale);
}

static int configure_timeout(void *data)
{
    (void)data;
    if (H.toplevel && !H.toplevel->configured_once) {
        logf_("no size from the app yet, configuring with KWin's default size");
        send_configure();
    }
    return 0;
}

// ---------------------------------------------------------------- wl_callback / regions

static void resource_destroy_request(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    wl_resource_destroy(resource);
}

static void region_add(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c, (void)r, (void)x, (void)y, (void)w, (void)h;
}

static const struct wl_region_interface region_impl = {
    .destroy = resource_destroy_request,
    .add = region_add,
    .subtract = region_add,
};

// ---------------------------------------------------------------- wl_surface

static struct surface *surface_from(struct wl_resource *resource)
{
    return resource ? wl_resource_get_user_data(resource) : NULL;
}

static void surface_attach(struct wl_client *c, struct wl_resource *r, struct wl_resource *buffer, int32_t x, int32_t y)
{
    (void)c, (void)x, (void)y;
    struct surface *s = surface_from(r);
    bufref_set(&s->pending_buffer, buffer);
    s->pending_attach = true;
    if (buffer && wl_resource_instance_of(buffer, &wl_buffer_interface, &dmabuf_buffer_impl))
        ((struct buffer *)wl_resource_get_user_data(buffer))->stale = true;
}

static void surface_damage(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c, (void)x, (void)y, (void)w, (void)h;
    surface_from(r)->pending_damage = true;
}

static void surface_damage_buffer(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c;
    const int32_t limit = 1 << 20; // clients may send INT32_MAX for "everything"
    struct surface *s = surface_from(r);
    if (w <= 0 || h <= 0)
        return;
    if (x < 0 || y < 0 || x > limit || y > limit || w > limit || h > limit)
        s->pending_damage = true;
    else
        s->pending_rect = rect_union(s->pending_rect, (struct rect){x, y, w, h});
}

static void surface_frame(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct surface *s = surface_from(r);
    struct wl_resource *cb = wl_resource_create(c, &wl_callback_interface, 1, id);
    if (!cb) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(cb, NULL, NULL, unlink_resource);
    wl_list_insert(s->pending_frames.prev, wl_resource_get_link(cb));
}

static void surface_set_region(struct wl_client *c, struct wl_resource *r, struct wl_resource *region)
{
    (void)c, (void)r, (void)region;
}

static struct surface *root_of(struct surface *s)
{
    while (s && s->parent)
        s = s->parent;
    return s;
}

// Part of the output that a surface covers now (empty without a buffer).
static struct rect surface_extent(struct surface *s, struct pixels *px)
{
    struct rect dst;
    int32_t ox = 0, oy = 0;
    for (struct surface *p = s->parent; p; p = p->parent) {
        ox += (int32_t)lround(p->x * H.scale);
        oy += (int32_t)lround(p->y * H.scale);
    }
    return surface_geometry(s, ox, oy, &dst, px) ? dst : (struct rect){0, 0, 0, 0};
}

static void surface_commit(struct wl_client *c, struct wl_resource *r)
{
    (void)c;
    struct surface *s = surface_from(r);
    bool geometry_changed = false;
    struct pixels px;
    const struct rect before = surface_extent(s, &px);
    if (s->pending_attach) {
        if (!!s->buffer.resource != !!s->pending_buffer.resource)
            geometry_changed = true;
        if (s->buffer.resource && s->buffer.resource != s->pending_buffer.resource)
            wl_buffer_send_release(s->buffer.resource);
        bufref_set(&s->buffer, s->pending_buffer.resource);
        bufref_set(&s->pending_buffer, NULL);
        s->pending_attach = false;
    }
    if (s->pending_viewport_set) {
        if (memcmp(s->src, s->pending_src, sizeof(s->src)) || memcmp(s->dst, s->pending_dst, sizeof(s->dst)))
            geometry_changed = true;
        memcpy(s->src, s->pending_src, sizeof(s->src));
        memcpy(s->dst, s->pending_dst, sizeof(s->dst));
        s->pending_viewport_set = false;
    }
    if (s->role == ROLE_SUBSURFACE && (s->x != s->pending_x || s->y != s->pending_y)) {
        s->x = s->pending_x;
        s->y = s->pending_y;
        geometry_changed = true;
    }
    struct surface *root = root_of(s);
    const bool visible = root && root == H.toplevel;
    if (visible && (geometry_changed || s->pending_damage || s->pending_rect.w > 0)) {
        // One bounding box per frame.
        const struct rect now = surface_extent(s, &px);
        const double sw = s->src[2] > 0 ? s->src[2] : px.width, sh = s->src[2] > 0 ? s->src[3] : px.height;
        if (geometry_changed && !wl_list_empty(&s->children)) {
            damage_full(); // the children moved too
        } else if (now.w > 0 && !geometry_changed && !s->pending_damage && fabs(sw - now.w) < 0.5 && fabs(sh - now.h) < 0.5) {
            // Same rule as blit(): buffer pixels map 1:1 to the output.
            struct rect d = s->pending_rect;
            d.x += now.x - (s->src[2] > 0 ? (int32_t)lround(s->src[0]) : 0);
            d.y += now.y - (s->src[2] > 0 ? (int32_t)lround(s->src[1]) : 0);
            damage_add(rect_intersect(d, now));
        } else {
            damage_add(before);
            damage_add(now);
        }
    }
    s->pending_damage = false;
    s->pending_rect = (struct rect){0, 0, 0, 0};
    // Frame callbacks of any surface in the tree are released with the next shown frame.
    move_list(&H.pending_frames, &s->pending_frames);
    move_list(&H.pending_feedbacks, &s->pending_feedbacks);
    if (s->role == ROLE_TOPLEVEL && s == H.toplevel) {
        if (!s->configured_once) {
            if (H.width > 0)
                send_configure();
            else
                wl_event_source_timer_update(H.configure_timer, 3000);
        }
        compose_and_send();
        if (H.app_fd < 0 || (!H.busy && H.damage.w <= 0))
            schedule_idle();
    } else if (!visible) {
        schedule_idle();
    }
    if (s == H.cursor)
        send_cursor();
}

static void surface_set_buffer_transform(struct wl_client *c, struct wl_resource *r, int32_t t)
{
    (void)c, (void)r, (void)t;
}

static void surface_set_buffer_scale(struct wl_client *c, struct wl_resource *r, int32_t scale)
{
    (void)c, (void)r, (void)scale;
}

static void surface_offset(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y)
{
    (void)c, (void)r, (void)x, (void)y;
}

static const struct wl_surface_interface surface_impl = {
    .destroy = resource_destroy_request,
    .attach = surface_attach,
    .damage = surface_damage,
    .frame = surface_frame,
    .set_opaque_region = surface_set_region,
    .set_input_region = surface_set_region,
    .commit = surface_commit,
    .set_buffer_transform = surface_set_buffer_transform,
    .set_buffer_scale = surface_set_buffer_scale,
    .damage_buffer = surface_damage_buffer,
    .offset = surface_offset,
};

static void destroy_resource_list(struct wl_list *list)
{
    struct wl_resource *r, *tmp;
    wl_resource_for_each_safe (r, tmp, list)
        wl_resource_destroy(r);
}

static void surface_resource_destroy(struct wl_resource *resource)
{
    struct surface *s = wl_resource_get_user_data(resource);
    if (H.toplevel == s) {
        H.toplevel = NULL;
        H.pointer_entered = false;
    }
    if (H.cursor == s)
        H.cursor = NULL;
    if (s->parent)
        wl_list_remove(&s->child_link);
    struct surface *child, *tmp;
    wl_list_for_each_safe (child, tmp, &s->children, child_link) {
        wl_list_remove(&child->child_link);
        wl_list_init(&child->child_link);
        child->parent = NULL;
    }
    if (s->subsurface)
        wl_resource_set_user_data(s->subsurface, NULL);
    if (s->xdg_surface)
        wl_resource_set_user_data(s->xdg_surface, NULL);
    if (s->xdg_toplevel)
        wl_resource_set_user_data(s->xdg_toplevel, NULL);
    if (s->viewport)
        wl_resource_set_user_data(s->viewport, NULL);
    destroy_resource_list(&s->pending_frames);
    destroy_resource_list(&s->pending_feedbacks);
    bufref_set(&s->buffer, NULL);
    bufref_set(&s->pending_buffer, NULL);
    damage_full();
    free(s);
}

static void compositor_create_surface(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct surface *s = calloc(1, sizeof(*s));
    struct wl_resource *res = s ? wl_resource_create(c, &wl_surface_interface, wl_resource_get_version(r), id) : NULL;
    if (!res) {
        free(s);
        wl_client_post_no_memory(c);
        return;
    }
    s->resource = res;
    bufref_init(&s->buffer);
    bufref_init(&s->pending_buffer);
    wl_list_init(&s->pending_frames);
    wl_list_init(&s->pending_feedbacks);
    wl_list_init(&s->children);
    wl_list_init(&s->child_link);
    s->src[2] = s->src[3] = s->pending_src[2] = s->pending_src[3] = -1;
    s->dst[0] = s->dst[1] = s->pending_dst[0] = s->pending_dst[1] = -1;
    wl_resource_set_implementation(res, &surface_impl, s, surface_resource_destroy);
}

static void compositor_create_region(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    (void)r;
    struct wl_resource *res = wl_resource_create(c, &wl_region_interface, 1, id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &region_impl, NULL, NULL);
}

static const struct wl_compositor_interface compositor_impl = {
    .create_surface = compositor_create_surface,
    .create_region = compositor_create_region,
};

static void bind_compositor(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &wl_compositor_interface, version, id);
    if (res)
        wl_resource_set_implementation(res, &compositor_impl, NULL, NULL);
}

// ---------------------------------------------------------------- subsurfaces

static struct surface *sub_surface(struct wl_resource *r)
{
    return wl_resource_get_user_data(r);
}

static void subsurface_destroy_res(struct wl_resource *r)
{
    struct surface *s = sub_surface(r);
    if (!s)
        return;
    s->subsurface = NULL;
    if (s->parent) {
        wl_list_remove(&s->child_link);
        wl_list_init(&s->child_link);
        s->parent = NULL;
    }
    s->role = ROLE_NONE;
    damage_full();
}

static void subsurface_set_position(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y)
{
    (void)c;
    struct surface *s = sub_surface(r);
    if (s) {
        s->pending_x = x;
        s->pending_y = y;
    }
}

static void restack(struct wl_resource *r, struct wl_resource *sibling_res, bool above)
{
    struct surface *s = sub_surface(r), *sibling = surface_from(sibling_res);
    if (!s || !s->parent || !sibling || sibling == s)
        return;
    wl_list_remove(&s->child_link);
    if (sibling == s->parent) {
        // the parent is always drawn first: "above the parent" = bottom of the children
        wl_list_insert(&s->parent->children, &s->child_link);
    } else if (sibling->parent == s->parent) {
        if (above)
            wl_list_insert(&sibling->child_link, &s->child_link);
        else
            wl_list_insert(sibling->child_link.prev, &s->child_link);
    } else {
        wl_list_insert(s->parent->children.prev, &s->child_link);
    }
    damage_full();
}

static void subsurface_place_above(struct wl_client *c, struct wl_resource *r, struct wl_resource *sibling)
{
    (void)c;
    restack(r, sibling, true);
}

static void subsurface_place_below(struct wl_client *c, struct wl_resource *r, struct wl_resource *sibling)
{
    (void)c;
    restack(r, sibling, false);
}

static void subsurface_noop(struct wl_client *c, struct wl_resource *r)
{
    (void)c, (void)r;
}

static const struct wl_subsurface_interface subsurface_impl = {
    .destroy = resource_destroy_request,
    .set_position = subsurface_set_position,
    .place_above = subsurface_place_above,
    .place_below = subsurface_place_below,
    .set_sync = subsurface_noop,
    .set_desync = subsurface_noop,
};

static void subcompositor_get_subsurface(struct wl_client *c, struct wl_resource *r, uint32_t id,
                                         struct wl_resource *surface_res, struct wl_resource *parent_res)
{
    (void)r;
    struct surface *s = surface_from(surface_res), *parent = surface_from(parent_res);
    struct wl_resource *res = wl_resource_create(c, &wl_subsurface_interface, 1, id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &subsurface_impl, s, subsurface_destroy_res);
    s->role = ROLE_SUBSURFACE;
    s->subsurface = res;
    s->parent = parent;
    wl_list_insert(parent->children.prev, &s->child_link);
}

static const struct wl_subcompositor_interface subcompositor_impl = {
    .destroy = resource_destroy_request,
    .get_subsurface = subcompositor_get_subsurface,
};

static void bind_subcompositor(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &wl_subcompositor_interface, version, id);
    if (res)
        wl_resource_set_implementation(res, &subcompositor_impl, NULL, NULL);
}

// ---------------------------------------------------------------- viewporter

static void viewport_destroy_res(struct wl_resource *r)
{
    struct surface *s = wl_resource_get_user_data(r);
    if (!s)
        return;
    s->viewport = NULL;
    s->pending_src[2] = s->pending_src[3] = -1;
    s->pending_dst[0] = s->pending_dst[1] = -1;
    s->pending_viewport_set = true;
}

static void viewport_set_source(struct wl_client *c, struct wl_resource *r, wl_fixed_t x, wl_fixed_t y, wl_fixed_t w,
                                wl_fixed_t h)
{
    (void)c;
    struct surface *s = wl_resource_get_user_data(r);
    if (!s)
        return;
    s->pending_src[0] = wl_fixed_to_double(x);
    s->pending_src[1] = wl_fixed_to_double(y);
    s->pending_src[2] = wl_fixed_to_double(w);
    s->pending_src[3] = wl_fixed_to_double(h);
    s->pending_viewport_set = true;
}

static void viewport_set_destination(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h)
{
    (void)c;
    struct surface *s = wl_resource_get_user_data(r);
    if (!s)
        return;
    s->pending_dst[0] = w;
    s->pending_dst[1] = h;
    s->pending_viewport_set = true;
}

static const struct wp_viewport_interface viewport_impl = {
    .destroy = resource_destroy_request,
    .set_source = viewport_set_source,
    .set_destination = viewport_set_destination,
};

static void viewporter_get_viewport(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface)
{
    (void)r;
    struct surface *s = surface_from(surface);
    struct wl_resource *res = wl_resource_create(c, &wp_viewport_interface, 1, id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &viewport_impl, s, viewport_destroy_res);
    s->viewport = res;
}

static const struct wp_viewporter_interface viewporter_impl = {
    .destroy = resource_destroy_request,
    .get_viewport = viewporter_get_viewport,
};

static void bind_viewporter(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &wp_viewporter_interface, version, id);
    if (res)
        wl_resource_set_implementation(res, &viewporter_impl, NULL, NULL);
}

// ---------------------------------------------------------------- single pixel buffers

static void single_pixel_create(struct wl_client *c, struct wl_resource *r, uint32_t id, uint32_t red, uint32_t green,
                                uint32_t blue, uint32_t alpha)
{
    (void)r;
    struct buffer *b = calloc(1, sizeof(*b));
    struct wl_resource *res = b ? wl_resource_create(c, &wl_buffer_interface, 1, id) : NULL;
    if (!res) {
        free(b);
        wl_client_post_no_memory(c);
        return;
    }
    b->kind = BUFFER_PIXEL;
    b->fd = -1;
    b->resource = res;
    // values are premultiplied, scaled to the full uint32 range
    b->rgba[0] = (uint8_t)(red >> 24);
    b->rgba[1] = (uint8_t)(green >> 24);
    b->rgba[2] = (uint8_t)(blue >> 24);
    b->rgba[3] = (uint8_t)(alpha >> 24);
    wl_resource_set_implementation(res, &pixel_buffer_impl, b, buffer_resource_destroy);
}

static const struct wp_single_pixel_buffer_manager_v1_interface single_pixel_impl = {
    .destroy = resource_destroy_request,
    .create_u32_rgba_buffer = single_pixel_create,
};

static void bind_single_pixel(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &wp_single_pixel_buffer_manager_v1_interface, version, id);
    if (res)
        wl_resource_set_implementation(res, &single_pixel_impl, NULL, NULL);
}

// ---------------------------------------------------------------- presentation

static void presentation_feedback(struct wl_client *c, struct wl_resource *r, struct wl_resource *surface, uint32_t id)
{
    (void)r;
    struct surface *s = surface_from(surface);
    struct wl_resource *res = wl_resource_create(c, &wp_presentation_feedback_interface, 1, id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, NULL, NULL, unlink_resource);
    wl_list_insert(s->pending_feedbacks.prev, wl_resource_get_link(res));
}

static const struct wp_presentation_interface presentation_impl = {
    .destroy = resource_destroy_request,
    .feedback = presentation_feedback,
};

static void bind_presentation(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &wp_presentation_interface, version, id);
    if (!res)
        return;
    wl_resource_set_implementation(res, &presentation_impl, NULL, NULL);
    wp_presentation_send_clock_id(res, CLOCK_MONOTONIC);
}

// ---------------------------------------------------------------- fractional scale

static void fractional_destroy_res(struct wl_resource *r)
{
    wl_list_remove(wl_resource_get_link(r));
}

static const struct wp_fractional_scale_v1_interface fractional_impl = {.destroy = resource_destroy_request};

static void fractional_get(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface)
{
    (void)r, (void)surface;
    struct wl_resource *res = wl_resource_create(c, &wp_fractional_scale_v1_interface, 1, id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &fractional_impl, NULL, fractional_destroy_res);
    wl_list_insert(&H.fractional, wl_resource_get_link(res));
    wp_fractional_scale_v1_send_preferred_scale(res, (uint32_t)lround(H.scale * 120));
}

static const struct wp_fractional_scale_manager_v1_interface fractional_manager_impl = {
    .destroy = resource_destroy_request,
    .get_fractional_scale = fractional_get,
};

static void bind_fractional(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &wp_fractional_scale_manager_v1_interface, version, id);
    if (res)
        wl_resource_set_implementation(res, &fractional_manager_impl, NULL, NULL);
}

// ---------------------------------------------------------------- pointer constraints (never granted)

static void constraint_set_region(struct wl_client *c, struct wl_resource *r, struct wl_resource *region)
{
    (void)c, (void)r, (void)region;
}

static void locked_set_hint(struct wl_client *c, struct wl_resource *r, wl_fixed_t x, wl_fixed_t y)
{
    (void)c, (void)r, (void)x, (void)y;
}

static const struct zwp_locked_pointer_v1_interface locked_impl = {
    .destroy = resource_destroy_request,
    .set_cursor_position_hint = locked_set_hint,
    .set_region = constraint_set_region,
};

static const struct zwp_confined_pointer_v1_interface confined_impl = {
    .destroy = resource_destroy_request,
    .set_region = constraint_set_region,
};

static void constraints_lock(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface,
                             struct wl_resource *pointer, struct wl_resource *region, uint32_t lifetime)
{
    (void)r, (void)surface, (void)pointer, (void)region, (void)lifetime;
    struct wl_resource *res = wl_resource_create(c, &zwp_locked_pointer_v1_interface, 1, id);
    if (res)
        wl_resource_set_implementation(res, &locked_impl, NULL, NULL);
}

static void constraints_confine(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface,
                                struct wl_resource *pointer, struct wl_resource *region, uint32_t lifetime)
{
    (void)r, (void)surface, (void)pointer, (void)region, (void)lifetime;
    struct wl_resource *res = wl_resource_create(c, &zwp_confined_pointer_v1_interface, 1, id);
    if (res)
        wl_resource_set_implementation(res, &confined_impl, NULL, NULL);
}

static const struct zwp_pointer_constraints_v1_interface constraints_impl = {
    .destroy = resource_destroy_request,
    .lock_pointer = constraints_lock,
    .confine_pointer = constraints_confine,
};

static void bind_constraints(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &zwp_pointer_constraints_v1_interface, version, id);
    if (res)
        wl_resource_set_implementation(res, &constraints_impl, NULL, NULL);
}

// ---------------------------------------------------------------- xdg-shell

static void xdg_noop(struct wl_client *c, struct wl_resource *r)
{
    (void)c, (void)r;
}

static void toplevel_set_parent(struct wl_client *c, struct wl_resource *r, struct wl_resource *p)
{
    (void)c, (void)r, (void)p;
}

static void toplevel_set_string(struct wl_client *c, struct wl_resource *r, const char *s)
{
    (void)c, (void)r, (void)s;
}

static void toplevel_show_menu(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial,
                               int32_t x, int32_t y)
{
    (void)c, (void)r, (void)seat, (void)serial, (void)x, (void)y;
}

static void toplevel_move(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial)
{
    (void)c, (void)r, (void)seat, (void)serial;
}

static void toplevel_resize(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial,
                            uint32_t edges)
{
    (void)c, (void)r, (void)seat, (void)serial, (void)edges;
}

static void toplevel_set_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h)
{
    (void)c, (void)r, (void)w, (void)h;
}

static void toplevel_set_fullscreen(struct wl_client *c, struct wl_resource *r, struct wl_resource *output)
{
    (void)c, (void)r, (void)output;
}

static const struct xdg_toplevel_interface toplevel_impl = {
    .destroy = resource_destroy_request,
    .set_parent = toplevel_set_parent,
    .set_title = toplevel_set_string,
    .set_app_id = toplevel_set_string,
    .show_window_menu = toplevel_show_menu,
    .move = toplevel_move,
    .resize = toplevel_resize,
    .set_max_size = toplevel_set_size,
    .set_min_size = toplevel_set_size,
    .set_maximized = xdg_noop,
    .unset_maximized = xdg_noop,
    .set_fullscreen = toplevel_set_fullscreen,
    .unset_fullscreen = xdg_noop,
    .set_minimized = xdg_noop,
};

static void toplevel_destroy_res(struct wl_resource *r)
{
    struct surface *s = wl_resource_get_user_data(r);
    if (!s)
        return;
    s->xdg_toplevel = NULL;
    if (H.toplevel == s) {
        H.toplevel = NULL;
        H.pointer_entered = false;
    }
    s->role = ROLE_NONE;
}

static void keyboard_enter_all(void);

static void xdg_surface_get_toplevel(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct surface *s = wl_resource_get_user_data(r);
    struct wl_resource *res = wl_resource_create(c, &xdg_toplevel_interface, wl_resource_get_version(r), id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &toplevel_impl, s, toplevel_destroy_res);
    if (!s)
        return;
    s->xdg_toplevel = res;
    s->role = ROLE_TOPLEVEL;
    if (H.toplevel && H.toplevel != s)
        logf_("a second toplevel replaces the first one");
    H.toplevel = s;
    H.pointer_entered = false;
    damage_full();
    keyboard_enter_all();
    // xdg-shell configures after the initial commit; this covers clients that wait first.
    wl_event_source_timer_update(H.configure_timer, 3000);
}

static void xdg_surface_get_popup(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *parent,
                                  struct wl_resource *positioner)
{
    (void)c, (void)r, (void)id, (void)parent, (void)positioner;
    wl_resource_post_error(r, XDG_WM_BASE_ERROR_INVALID_POPUP_PARENT, "popups are not supported by this host");
}

static void xdg_surface_set_geometry(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c, (void)r, (void)x, (void)y, (void)w, (void)h;
}

static void xdg_surface_ack(struct wl_client *c, struct wl_resource *r, uint32_t serial)
{
    (void)c, (void)r, (void)serial;
}

static const struct xdg_surface_interface xdg_surface_impl = {
    .destroy = resource_destroy_request,
    .get_toplevel = xdg_surface_get_toplevel,
    .get_popup = xdg_surface_get_popup,
    .set_window_geometry = xdg_surface_set_geometry,
    .ack_configure = xdg_surface_ack,
};

static void xdg_surface_destroy_res(struct wl_resource *r)
{
    struct surface *s = wl_resource_get_user_data(r);
    if (s)
        s->xdg_surface = NULL;
}

static void positioner_set_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h)
{
    (void)c, (void)r, (void)w, (void)h;
}

static void positioner_set_rect(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c, (void)r, (void)x, (void)y, (void)w, (void)h;
}

static void positioner_set_u(struct wl_client *c, struct wl_resource *r, uint32_t v)
{
    (void)c, (void)r, (void)v;
}

static void positioner_set_offset(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y)
{
    (void)c, (void)r, (void)x, (void)y;
}

static const struct xdg_positioner_interface positioner_impl = {
    .destroy = resource_destroy_request,
    .set_size = positioner_set_size,
    .set_anchor_rect = positioner_set_rect,
    .set_anchor = positioner_set_u,
    .set_gravity = positioner_set_u,
    .set_constraint_adjustment = positioner_set_u,
    .set_offset = positioner_set_offset,
    .set_reactive = xdg_noop,
    .set_parent_size = positioner_set_size,
    .set_parent_configure = positioner_set_u,
};

static void wm_create_positioner(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *res = wl_resource_create(c, &xdg_positioner_interface, wl_resource_get_version(r), id);
    if (res)
        wl_resource_set_implementation(res, &positioner_impl, NULL, NULL);
}

static void wm_get_xdg_surface(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface)
{
    struct surface *s = surface_from(surface);
    struct wl_resource *res = wl_resource_create(c, &xdg_surface_interface, wl_resource_get_version(r), id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &xdg_surface_impl, s, xdg_surface_destroy_res);
    s->xdg_surface = res;
}

static void wm_pong(struct wl_client *c, struct wl_resource *r, uint32_t serial)
{
    (void)c, (void)r, (void)serial;
}

static const struct xdg_wm_base_interface wm_base_impl = {
    .destroy = resource_destroy_request,
    .create_positioner = wm_create_positioner,
    .get_xdg_surface = wm_get_xdg_surface,
    .pong = wm_pong,
};

static void bind_wm_base(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &xdg_wm_base_interface, version, id);
    if (res)
        wl_resource_set_implementation(res, &wm_base_impl, NULL, NULL);
}

// ---------------------------------------------------------------- linux-dmabuf

struct dmabuf_params {
    int fd;
    uint32_t offset, stride;
    bool used;
};

static void params_destroy_res(struct wl_resource *r)
{
    struct dmabuf_params *p = wl_resource_get_user_data(r);
    if (!p)
        return;
    if (p->fd >= 0)
        close(p->fd);
    free(p);
}

static void params_add(struct wl_client *c, struct wl_resource *r, int32_t fd, uint32_t plane, uint32_t offset,
                       uint32_t stride, uint32_t mod_hi, uint32_t mod_lo)
{
    (void)c;
    struct dmabuf_params *p = wl_resource_get_user_data(r);
    if (plane != 0 || p->fd >= 0 || ((uint64_t)mod_hi << 32 | mod_lo) != 0) {
        close(fd);
        wl_resource_post_error(r, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX, "only one linear plane is supported");
        return;
    }
    p->fd = fd;
    p->offset = offset;
    p->stride = stride;
}

static struct wl_resource *params_make_buffer(struct wl_client *c, struct wl_resource *r, uint32_t id, int32_t w,
                                              int32_t h, uint32_t format)
{
    struct dmabuf_params *p = wl_resource_get_user_data(r);
    if (p->used) {
        wl_resource_post_error(r, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED, "params already used");
        return NULL;
    }
    p->used = true;
    if (p->fd < 0 || w <= 0 || h <= 0 || p->stride < (uint32_t)w * 4
        || (format != DRM_ABGR8888 && format != DRM_XBGR8888 && format != DRM_ARGB8888 && format != DRM_XRGB8888))
        return NULL;
    struct buffer *b = calloc(1, sizeof(*b));
    struct wl_resource *res = b ? wl_resource_create(c, &wl_buffer_interface, 1, id) : NULL;
    if (!res) {
        free(b);
        return NULL;
    }
    b->kind = BUFFER_DMABUF;
    b->resource = res;
    b->fd = p->fd;
    p->fd = -1;
    b->offset = p->offset;
    b->stride = p->stride;
    b->width = w;
    b->height = h;
    b->format = format;
    wl_resource_set_implementation(res, &dmabuf_buffer_impl, b, buffer_resource_destroy);
    return res;
}

static void params_create(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h, uint32_t format, uint32_t flags)
{
    (void)flags;
    struct wl_resource *res = params_make_buffer(c, r, 0, w, h, format);
    if (res)
        zwp_linux_buffer_params_v1_send_created(r, res);
    else if (wl_resource_get_user_data(r))
        zwp_linux_buffer_params_v1_send_failed(r);
}

static void params_create_immed(struct wl_client *c, struct wl_resource *r, uint32_t id, int32_t w, int32_t h,
                                uint32_t format, uint32_t flags)
{
    (void)flags;
    if (!params_make_buffer(c, r, id, w, h, format))
        wl_resource_post_error(r, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_WL_BUFFER, "unsupported dma-buf");
}

static const struct zwp_linux_buffer_params_v1_interface params_impl = {
    .destroy = resource_destroy_request,
    .add = params_add,
    .create = params_create,
    .create_immed = params_create_immed,
};

static void dmabuf_create_params(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct dmabuf_params *p = calloc(1, sizeof(*p));
    struct wl_resource *res = p ? wl_resource_create(c, &zwp_linux_buffer_params_v1_interface, wl_resource_get_version(r), id) : NULL;
    if (!res) {
        free(p);
        wl_client_post_no_memory(c);
        return;
    }
    p->fd = -1;
    wl_resource_set_implementation(res, &params_impl, p, params_destroy_res);
}

static const uint32_t dmabuf_formats[] = {DRM_ABGR8888, DRM_XBGR8888};
#define DMABUF_FORMAT_COUNT (sizeof(dmabuf_formats) / sizeof(dmabuf_formats[0]))

static const struct zwp_linux_dmabuf_feedback_v1_interface feedback_impl = {.destroy = resource_destroy_request};

static void send_feedback(struct wl_resource *res)
{
    struct entry {
        uint32_t format, pad;
        uint64_t modifier;
    } table[DMABUF_FORMAT_COUNT];
    for (size_t i = 0; i < DMABUF_FORMAT_COUNT; i++)
        table[i] = (struct entry){dmabuf_formats[i], 0, 0};
    int fd = memfd_create("archdroid-dmabuf-formats", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0 || write(fd, table, sizeof(table)) != (ssize_t)sizeof(table)) {
        if (fd >= 0)
            close(fd);
        return;
    }
    fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL);
    zwp_linux_dmabuf_feedback_v1_send_format_table(res, fd, sizeof(table));
    close(fd);
    // udmabuf's device number: KWin maps it to its software render device.
    dev_t device = makedev(10, 125);
    struct wl_array dev;
    wl_array_init(&dev);
    memcpy(wl_array_add(&dev, sizeof(device)), &device, sizeof(device));
    zwp_linux_dmabuf_feedback_v1_send_main_device(res, &dev);
    zwp_linux_dmabuf_feedback_v1_send_tranche_target_device(res, &dev);
    wl_array_release(&dev);
    struct wl_array indices;
    wl_array_init(&indices);
    for (uint16_t i = 0; i < DMABUF_FORMAT_COUNT; i++)
        memcpy(wl_array_add(&indices, sizeof(uint16_t)), &i, sizeof(uint16_t));
    zwp_linux_dmabuf_feedback_v1_send_tranche_formats(res, &indices);
    wl_array_release(&indices);
    zwp_linux_dmabuf_feedback_v1_send_tranche_flags(res, 0);
    zwp_linux_dmabuf_feedback_v1_send_tranche_done(res);
    zwp_linux_dmabuf_feedback_v1_send_done(res);
}

static void dmabuf_get_feedback(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *res = wl_resource_create(c, &zwp_linux_dmabuf_feedback_v1_interface, wl_resource_get_version(r), id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &feedback_impl, NULL, NULL);
    send_feedback(res);
}

static void dmabuf_get_surface_feedback(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface)
{
    (void)surface;
    dmabuf_get_feedback(c, r, id);
}

static const struct zwp_linux_dmabuf_v1_interface dmabuf_impl = {
    .destroy = resource_destroy_request,
    .create_params = dmabuf_create_params,
    .get_default_feedback = dmabuf_get_feedback,
    .get_surface_feedback = dmabuf_get_surface_feedback,
};

static void bind_dmabuf(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &zwp_linux_dmabuf_v1_interface, version, id);
    if (res)
        wl_resource_set_implementation(res, &dmabuf_impl, NULL, NULL);
}

// ---------------------------------------------------------------- seat

static void send_cursor(void)
{
    struct rect dst;
    struct pixels px;
    if (H.app_fd < 0)
        return;
    if (!H.cursor || !surface_geometry(H.cursor, 0, 0, &dst, &px) || px.solid || dst.w > 1024 || dst.h > 1024) {
        send_line("cursor none\n");
        return;
    }
    size_t size = (size_t)dst.w * dst.h * 4;
    uint8_t *image = calloc(1, size);
    if (!image)
        return;
    const double *src = H.cursor->src;
    double sx = 0, sy = 0, sw = px.width, sh = px.height;
    if (src[2] > 0)
        sx = src[0], sy = src[1], sw = src[2], sh = src[3];
    for (int32_t y = 0; y < dst.h; y++) {
        int32_t by = (int32_t)(sy + (y + 0.5) * sh / dst.h);
        for (int32_t x = 0; x < dst.w; x++) {
            int32_t bx = (int32_t)(sx + (x + 0.5) * sw / dst.w);
            if (bx < 0 || by < 0 || bx >= px.width || by >= px.height)
                continue;
            const uint8_t *sp = px.data + (size_t)by * px.stride + (size_t)bx * 4;
            uint8_t *dp = image + ((size_t)y * dst.w + x) * 4;
            dp[0] = sp[px.bgra ? 2 : 0];
            dp[1] = sp[1];
            dp[2] = sp[px.bgra ? 0 : 2];
            dp[3] = px.alpha ? sp[3] : 255;
        }
    }
    // A few names in turn: the app may still be reading the previous image.
    char name[32], path[512];
    snprintf(name, sizeof(name), "cursor-%u", H.cursor_seq++ % 8);
    snprintf(path, sizeof(path), "%s/%s", H.dir, name);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        if (write(fd, image, size) == (ssize_t)size)
            send_line("cursor %d %d %d %d %s\n", dst.w, dst.h, (int)lround(H.cursor_x * H.scale),
                      (int)lround(H.cursor_y * H.scale), name);
        close(fd);
    }
    free(image);
}

static void pointer_set_cursor(struct wl_client *c, struct wl_resource *r, uint32_t serial, struct wl_resource *surface,
                               int32_t x, int32_t y)
{
    (void)c, (void)r, (void)serial;
    struct surface *s = surface_from(surface);
    if (s == H.cursor && x == H.cursor_x && y == H.cursor_y)
        return;
    H.cursor = s;
    H.cursor_x = x;
    H.cursor_y = y;
    if (!s || s->buffer.resource) // otherwise its first commit sends it
        send_cursor();
}

static const struct wl_pointer_interface pointer_impl = {
    .set_cursor = pointer_set_cursor,
    .release = resource_destroy_request,
};

static const struct wl_keyboard_interface keyboard_impl = {.release = resource_destroy_request};
static const struct wl_touch_interface touch_impl = {.release = resource_destroy_request};

static void send_keymap(struct wl_resource *kb)
{
    if (!H.keymap)
        return;
    int fd = memfd_create("archdroid-keymap", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0)
        return;
    if (write(fd, H.keymap, H.keymap_size) == (ssize_t)H.keymap_size) {
        fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL);
        wl_keyboard_send_keymap(kb, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, (uint32_t)H.keymap_size);
    }
    close(fd);
}

static bool same_client(struct wl_resource *a, struct wl_resource *b)
{
    return wl_resource_get_client(a) == wl_resource_get_client(b);
}

static void keyboard_enter_one(struct wl_resource *kb)
{
    if (!H.toplevel || !same_client(kb, H.toplevel->resource))
        return;
    struct wl_array keys;
    wl_array_init(&keys);
    uint32_t serial = wl_display_next_serial(H.display);
    wl_keyboard_send_enter(kb, serial, H.toplevel->resource, &keys);
    wl_keyboard_send_modifiers(kb, serial, 0, 0, 0, 0);
    wl_array_release(&keys);
}

static void keyboard_enter_all(void)
{
    struct wl_resource *kb;
    wl_resource_for_each (kb, &H.keyboards)
        keyboard_enter_one(kb);
}

static void seat_get_pointer(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *res = wl_resource_create(c, &wl_pointer_interface, wl_resource_get_version(r), id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &pointer_impl, NULL, unlink_resource);
    wl_list_insert(&H.pointers, wl_resource_get_link(res));
    H.pointer_entered = false;
}

static void seat_get_keyboard(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *res = wl_resource_create(c, &wl_keyboard_interface, wl_resource_get_version(r), id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &keyboard_impl, NULL, unlink_resource);
    wl_list_insert(&H.keyboards, wl_resource_get_link(res));
    if (wl_resource_get_version(res) >= WL_KEYBOARD_REPEAT_INFO_SINCE_VERSION)
        wl_keyboard_send_repeat_info(res, 25, 400);
    send_keymap(res);
    keyboard_enter_one(res);
}

static void seat_get_touch(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *res = wl_resource_create(c, &wl_touch_interface, wl_resource_get_version(r), id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &touch_impl, NULL, unlink_resource);
    wl_list_insert(&H.touches, wl_resource_get_link(res));
}

static const struct wl_seat_interface seat_impl = {
    .get_pointer = seat_get_pointer,
    .get_keyboard = seat_get_keyboard,
    .get_touch = seat_get_touch,
    .release = resource_destroy_request,
};

static void bind_seat(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &wl_seat_interface, version, id);
    if (!res)
        return;
    wl_resource_set_implementation(res, &seat_impl, NULL, NULL);
    wl_seat_send_capabilities(res, WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD | WL_SEAT_CAPABILITY_TOUCH);
    if (version >= WL_SEAT_NAME_SINCE_VERSION)
        wl_seat_send_name(res, "archdroid");
}

static const struct zwp_pointer_gesture_swipe_v1_interface swipe_impl = {.destroy = resource_destroy_request};
static const struct zwp_pointer_gesture_pinch_v1_interface pinch_impl = {.destroy = resource_destroy_request};

// Never used: three fingers are gestures of the app itself.
static void gestures_get_swipe(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *pointer)
{
    (void)pointer;
    struct wl_resource *res = wl_resource_create(c, &zwp_pointer_gesture_swipe_v1_interface, wl_resource_get_version(r), id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &swipe_impl, NULL, NULL);
}

static void gestures_get_pinch(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *pointer)
{
    (void)pointer;
    struct wl_resource *res = wl_resource_create(c, &zwp_pointer_gesture_pinch_v1_interface, wl_resource_get_version(r), id);
    if (!res) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(res, &pinch_impl, NULL, unlink_resource);
    wl_list_insert(&H.pinches, wl_resource_get_link(res));
}

// Version 1: "release" and hold gestures came later.
static const struct zwp_pointer_gestures_v1_interface gestures_impl = {
    .get_swipe_gesture = gestures_get_swipe,
    .get_pinch_gesture = gestures_get_pinch,
};

static void bind_gestures(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *res = wl_resource_create(c, &zwp_pointer_gestures_v1_interface, version, id);
    if (res)
        wl_resource_set_implementation(res, &gestures_impl, NULL, NULL);
}

static bool build_keymap(void)
{
    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!ctx)
        return false;
    const char *layout = getenv("ARCHDROID_XKB_LAYOUT");
    struct xkb_rule_names names = {.layout = layout && *layout ? layout : "us"};
    struct xkb_keymap *keymap = xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!keymap) {
        xkb_context_unref(ctx);
        return false;
    }
    H.keymap = xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
    H.keymap_size = H.keymap ? strlen(H.keymap) + 1 : 0;
    xkb_keymap_unref(keymap);
    xkb_context_unref(ctx);
    return H.keymap != NULL;
}

// ---------------------------------------------------------------- input from the app

static wl_fixed_t to_logical(double device)
{
    return wl_fixed_from_double(device / H.scale);
}

static void pointer_frame(struct wl_resource *p)
{
    if (wl_resource_get_version(p) >= WL_POINTER_FRAME_SINCE_VERSION)
        wl_pointer_send_frame(p);
}

static void input_pointer_move(double x, double y)
{
    if (!H.toplevel)
        return;
    struct wl_resource *p;
    wl_resource_for_each (p, &H.pointers) {
        if (!same_client(p, H.toplevel->resource))
            continue;
        if (!H.pointer_entered)
            wl_pointer_send_enter(p, wl_display_next_serial(H.display), H.toplevel->resource, to_logical(x), to_logical(y));
        // Also after enter: KWin ignores the position in it, so the first click would land elsewhere.
        wl_pointer_send_motion(p, now_ms(), to_logical(x), to_logical(y));
        pointer_frame(p);
    }
    H.pointer_entered = true;
}

static void input_pointer_button(uint32_t code, uint32_t pressed)
{
    if (!H.toplevel || !H.pointer_entered)
        return;
    struct wl_resource *p;
    wl_resource_for_each (p, &H.pointers) {
        if (!same_client(p, H.toplevel->resource))
            continue;
        wl_pointer_send_button(p, wl_display_next_serial(H.display), now_ms(), code,
                               pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
        pointer_frame(p);
    }
}

static void input_pointer_axis(double dx, double dy)
{
    if (!H.toplevel || !H.pointer_entered)
        return;
    struct wl_resource *p;
    wl_resource_for_each (p, &H.pointers) {
        if (!same_client(p, H.toplevel->resource))
            continue;
        if (dy != 0)
            wl_pointer_send_axis(p, now_ms(), WL_POINTER_AXIS_VERTICAL_SCROLL, wl_fixed_from_double(dy));
        if (dx != 0)
            wl_pointer_send_axis(p, now_ms(), WL_POINTER_AXIS_HORIZONTAL_SCROLL, wl_fixed_from_double(dx));
        pointer_frame(p);
    }
}

static void input_pinch_begin(void)
{
    if (!H.toplevel || !H.pointer_entered || H.pinching)
        return;
    H.pinching = true;
    struct wl_resource *g;
    wl_resource_for_each (g, &H.pinches)
        if (same_client(g, H.toplevel->resource))
            zwp_pointer_gesture_pinch_v1_send_begin(g, wl_display_next_serial(H.display), now_ms(), H.toplevel->resource, 2);
}

static void input_pinch(double scale, double dx, double dy)
{
    if (!H.toplevel || !H.pinching)
        return;
    struct wl_resource *g;
    wl_resource_for_each (g, &H.pinches)
        if (same_client(g, H.toplevel->resource))
            zwp_pointer_gesture_pinch_v1_send_update(g, now_ms(), to_logical(dx), to_logical(dy), wl_fixed_from_double(scale), 0);
}

static void input_pinch_end(bool cancelled)
{
    if (!H.pinching)
        return;
    H.pinching = false;
    if (!H.toplevel)
        return;
    struct wl_resource *g;
    wl_resource_for_each (g, &H.pinches)
        if (same_client(g, H.toplevel->resource))
            zwp_pointer_gesture_pinch_v1_send_end(g, wl_display_next_serial(H.display), now_ms(), cancelled);
}

static void input_touch(const char *what, int32_t id, double x, double y)
{
    if (!H.toplevel)
        return;
    struct wl_resource *t;
    wl_resource_for_each (t, &H.touches) {
        if (!same_client(t, H.toplevel->resource))
            continue;
        if (!strcmp(what, "down"))
            wl_touch_send_down(t, wl_display_next_serial(H.display), now_ms(), H.toplevel->resource, id, to_logical(x),
                               to_logical(y));
        else if (!strcmp(what, "move"))
            wl_touch_send_motion(t, now_ms(), id, to_logical(x), to_logical(y));
        else if (!strcmp(what, "up"))
            wl_touch_send_up(t, wl_display_next_serial(H.display), now_ms(), id);
        else if (!strcmp(what, "frame"))
            wl_touch_send_frame(t);
        else if (!strcmp(what, "cancel"))
            wl_touch_send_cancel(t);
    }
}

static bool keys_down[256]; // held by the app

static void input_key(uint32_t code, uint32_t pressed)
{
    if (code < 256)
        keys_down[code] = pressed;
    if (!H.toplevel)
        return;
    struct wl_resource *kb;
    wl_resource_for_each (kb, &H.keyboards) {
        if (!same_client(kb, H.toplevel->resource))
            continue;
        wl_keyboard_send_key(kb, wl_display_next_serial(H.display), now_ms(), code,
                             pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
    }
}

// Current scale for kwin-hooks.so (what KWin reports to Plasma's display settings).
static void write_scale_file(void)
{
    const char *path = getenv("ARCHDROID_SCALE_FILE");
    if (!path || !*path)
        return;
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s.new", path);
    FILE *file = fopen(tmp, "we");
    if (!file)
        return;
    fprintf(file, "%.4f\n", H.scale);
    if (fclose(file) == 0)
        rename(tmp, path);
}

// Live scale change (app panel, or Plasma's display settings via kwin-hooks.so):
// KWin takes the new preferred scale at the next configure. The app stores it.
static void set_scale(double scale)
{
    if (!(scale >= 1.0 && scale <= 3.0)) {
        logf_("scale %.3f out of range 1-3, clamped", scale);
        scale = scale < 1.0 ? 1.0 : 3.0; // NaN ends here too
    }
    scale = round(scale * 120) / 120; // fractional-scale-v1 precision
    if (fabs(scale - H.scale) < 1e-6)
        return;
    H.scale = scale;
    logf_("scale %.3f", scale);
    write_scale_file();
    struct wl_resource *r;
    wl_resource_for_each (r, &H.fractional)
        wp_fractional_scale_v1_send_preferred_scale(r, (uint32_t)lround(scale * 120));
    if (H.width > 0)
        send_configure();
    H.need_full = true;
    send_line("scale %.4f\n", scale);
}

static void app_set_size(int32_t w, int32_t h)
{
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return;
    if (w == H.width && h == H.height)
        return;
    H.width = w;
    H.height = h;
    logf_("app surface %dx%d", w, h);
    if (H.toplevel && H.toplevel->xdg_toplevel)
        send_configure();
    H.need_full = true;
}

static void app_line(char *line)
{
    char what[16];
    double x, y, scale;
    int32_t id, a, b;
    unsigned u, v;
    if (sscanf(line, "size %d %d", &a, &b) == 2) {
        app_set_size(a, b);
        compose_and_send();
    } else if (sscanf(line, "scale %lf", &x) == 1) {
        set_scale(x);
    } else if (sscanf(line, "ack %u", &u) == 1) {
        if (u == H.seq && H.busy) {
            H.busy = false;
            fire_list(&H.inflight_frames, &H.inflight_feedbacks);
            compose_and_send();
        }
    } else if (sscanf(line, "touch %15s %d %lf %lf", what, &id, &x, &y) == 4) {
        input_touch(what, id, x, y);
    } else if (sscanf(line, "touch %15s", what) == 1) {
        input_touch(what, 0, 0, 0);
    } else if (sscanf(line, "ptr move %lf %lf", &x, &y) == 2) {
        input_pointer_move(x, y);
    } else if (sscanf(line, "ptr button %u %u", &u, &v) == 2) {
        input_pointer_button(u, v);
    } else if (sscanf(line, "ptr axis %lf %lf", &x, &y) == 2) {
        input_pointer_axis(x, y);
    } else if (sscanf(line, "ptr pinch %lf %lf %lf", &scale, &x, &y) == 3) {
        input_pinch(scale, x, y);
    } else if (!strcmp(line, "ptr pinch begin")) {
        input_pinch_begin();
    } else if (!strcmp(line, "ptr pinch end") || !strcmp(line, "ptr pinch cancel")) {
        input_pinch_end(!strcmp(line, "ptr pinch cancel"));
    } else if (sscanf(line, "key %u %u", &u, &v) == 2) {
        input_key(u, v);
    } else if (*line) {
        logf_("unknown app message: %s", line);
    }
}

static void app_disconnect(void)
{
    input_pinch_end(true);
    if (H.app_source)
        wl_event_source_remove(H.app_source);
    H.app_source = NULL;
    if (H.app_fd >= 0)
        close(H.app_fd);
    H.app_fd = -1;
    H.busy = false;
    H.inlen = 0;
    // The app can no longer report releases: a held Ctrl or Alt would stay pressed in Plasma.
    for (uint32_t code = 0; code < 256; code++)
        if (keys_down[code])
            input_key(code, 0);
    // frames shown to a vanished app count as presented
    fire_list(&H.inflight_frames, &H.inflight_feedbacks);
    schedule_idle();
    logf_("app disconnected");
}

static int app_readable(int fd, uint32_t mask, void *data)
{
    (void)data;
    if (mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR)) {
        app_disconnect();
        return 0;
    }
    ssize_t n = read(fd, H.inbuf + H.inlen, sizeof(H.inbuf) - 1 - H.inlen);
    if (n <= 0) {
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return 0;
        app_disconnect();
        return 0;
    }
    H.inlen += (size_t)n;
    H.inbuf[H.inlen] = 0;
    char *start = H.inbuf, *nl;
    while ((nl = strchr(start, '\n'))) {
        *nl = 0;
        app_line(start);
        start = nl + 1;
    }
    H.inlen -= (size_t)(start - H.inbuf);
    memmove(H.inbuf, start, H.inlen);
    if (H.inlen == sizeof(H.inbuf) - 1)
        H.inlen = 0; // overlong line: drop
    return 0;
}

static int app_accept(int fd, uint32_t mask, void *data)
{
    (void)mask, (void)data;
    int client = accept4(fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (client < 0)
        return 0;
    // The socket lives in the app's private storage (mode 0600): only the app's uid reaches it.
    if (H.app_fd >= 0)
        app_disconnect();
    H.app_fd = client;
    H.app_source = wl_event_loop_add_fd(H.loop, client, WL_EVENT_READABLE, app_readable, NULL);
    H.busy = false;
    H.need_full = true;
    logf_("app connected");
    if (H.cursor)
        send_cursor();
    compose_and_send();
    return 0;
}

static bool listen_app(void)
{
    const char *path = getenv("ARCHDROID_DISPLAY_SOCKET");
    if (!path || !*path)
        path = "/tmp/archdroid-run/display.sock";
    snprintf(H.dir, sizeof(H.dir), "%s", path);
    char *slash = strrchr(H.dir, '/');
    if (!slash)
        return false;
    *slash = 0;
    mkdir(H.dir, 0700);
    unlink(path);
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    if (strlen(path) >= sizeof(addr.sun_path))
        return false;
    strcpy(addr.sun_path, path);
    H.listen_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (H.listen_fd < 0 || bind(H.listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(H.listen_fd, 2) != 0) {
        logf_("cannot listen on %s: %s", path, strerror(errno));
        return false;
    }
    chmod(path, 0600);
    H.listen_source = wl_event_loop_add_fd(H.loop, H.listen_fd, WL_EVENT_READABLE, app_accept, NULL);
    logf_("app socket %s", path);
    return true;
}

// Control socket: one-shot connections carrying "scale S" lines (kwin-hooks.so, app service).
static int control_accept(int fd, uint32_t mask, void *data)
{
    (void)mask, (void)data;
    int client = accept4(fd, NULL, NULL, SOCK_CLOEXEC);
    if (client < 0)
        return 0;
    struct timeval tv = {.tv_sec = 0, .tv_usec = 300000};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    char buf[256];
    size_t len = 0;
    ssize_t n;
    while (len < sizeof(buf) - 1 && (n = read(client, buf + len, sizeof(buf) - 1 - len)) > 0)
        len += (size_t)n;
    close(client);
    buf[len] = 0;
    double scale;
    for (char *line = strtok(buf, "\n"); line; line = strtok(NULL, "\n")) {
        if (sscanf(line, "scale %lf", &scale) == 1)
            set_scale(scale);
        else if (*line)
            logf_("unknown control message: %s", line);
    }
    return 0;
}

static void listen_control(void)
{
    const char *path = getenv("ARCHDROID_CONTROL_SOCKET");
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    if (!path || !*path || strlen(path) >= sizeof(addr.sun_path))
        return;
    strcpy(addr.sun_path, path);
    unlink(path);
    H.control_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (H.control_fd < 0 || bind(H.control_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0
        || listen(H.control_fd, 4) != 0) {
        logf_("cannot listen on %s: %s", path, strerror(errno));
        return;
    }
    chmod(path, 0600);
    H.control_source = wl_event_loop_add_fd(H.loop, H.control_fd, WL_EVENT_READABLE, control_accept, NULL);
    logf_("control socket %s", path);
}

static int on_signal(int sig, void *data)
{
    (void)data;
    logf_("signal %d, exiting", sig);
    wl_display_terminate(H.display);
    return 0;
}

int main(void)
{
    H.app_fd = H.listen_fd = H.control_fd = -1;
    const char *coherent = getenv("ARCHDROID_DMABUF_COHERENT");
    dmabuf_coherent = coherent && *coherent == '1';
    const char *scale = getenv("ARCHDROID_SCALE");
    H.scale = scale ? atof(scale) : 1.0;
    if (!(H.scale >= 1.0 && H.scale <= 4.0))
        H.scale = 1.0;
    wl_list_init(&H.pointers);
    wl_list_init(&H.pinches);
    wl_list_init(&H.keyboards);
    wl_list_init(&H.touches);
    wl_list_init(&H.pending_frames);
    wl_list_init(&H.pending_feedbacks);
    wl_list_init(&H.inflight_frames);
    wl_list_init(&H.inflight_feedbacks);
    wl_list_init(&H.fractional);
    signal(SIGPIPE, SIG_IGN);
    if (!build_keymap())
        logf_("WARNING: no keymap (libxkbcommon/xkeyboard-config)");
    H.display = wl_display_create();
    if (!H.display)
        return 1;
    H.loop = wl_display_get_event_loop(H.display);
    const char *name = getenv("ARCHDROID_HOST_DISPLAY");
    if (!name || !*name)
        name = "archdroid-host";
    if (wl_display_add_socket(H.display, name) != 0) {
        logf_("cannot create Wayland socket %s (XDG_RUNTIME_DIR set?)", name);
        return 1;
    }
    if (!listen_app())
        return 1;
    listen_control();
    write_scale_file();
    wl_display_init_shm(H.display);
    wl_display_add_shm_format(H.display, WL_SHM_FORMAT_ABGR8888);
    wl_display_add_shm_format(H.display, WL_SHM_FORMAT_XBGR8888);
    wl_global_create(H.display, &wl_compositor_interface, 5, NULL, bind_compositor);
    wl_global_create(H.display, &wl_subcompositor_interface, 1, NULL, bind_subcompositor);
    wl_global_create(H.display, &xdg_wm_base_interface, 5, NULL, bind_wm_base);
    wl_global_create(H.display, &wp_viewporter_interface, 1, NULL, bind_viewporter);
    wl_global_create(H.display, &wp_single_pixel_buffer_manager_v1_interface, 1, NULL, bind_single_pixel);
    // Before the seat: KWin asks for the gestures as soon as it has the pointer.
    wl_global_create(H.display, &zwp_pointer_gestures_v1_interface, 1, NULL, bind_gestures);
    wl_global_create(H.display, &wl_seat_interface, 7, NULL, bind_seat);
    wl_global_create(H.display, &zwp_pointer_constraints_v1_interface, 1, NULL, bind_constraints);
    wl_global_create(H.display, &wp_presentation_interface, 1, NULL, bind_presentation);
    wl_global_create(H.display, &zwp_linux_dmabuf_v1_interface, 4, NULL, bind_dmabuf);
    wl_global_create(H.display, &wp_fractional_scale_manager_v1_interface, 1, NULL, bind_fractional);
    H.idle_timer = wl_event_loop_add_timer(H.loop, idle_tick, NULL);
    H.configure_timer = wl_event_loop_add_timer(H.loop, configure_timeout, NULL);
    wl_event_loop_add_signal(H.loop, SIGTERM, on_signal, NULL);
    wl_event_loop_add_signal(H.loop, SIGINT, on_signal, NULL);
    logf_("ready: WAYLAND_DISPLAY=%s scale %.2f", name, H.scale);
    printf("ARCHDROID_DISPLAY_READY\n");
    fflush(stdout);
    wl_display_run(H.display);
    wl_display_destroy_clients(H.display);
    wl_display_destroy(H.display);
    return 0;
}
