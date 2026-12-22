// ArchDroid camera: a PipeWire "Video/Source" node ("Fotocamera Android") fed by the app.
//
// Android keeps /dev/video* to its camera server, so the app captures with Camera2
// (CameraBridge.java) and writes frames into a FIFO; this program publishes them to
// PipeWire, where GStreamer (Kamoso), browsers and OBS find a camera.
//
//   $ARCHDROID_CAMERA_FIFO   frames from the app: "ADCF" + u32 payload size + I420 1280x720
//   $ARCHDROID_CAMERA_STATE  "on" while a consumer streams from the node, else "off":
//                            the app opens the Android camera only while it reads "on".
//   $ARCHDROID_CAMERA_NAME, $ARCHDROID_CAMERA_DESCRIPTION  node name / label (one process per
//                            Android camera: front and back).
//
// The node drives its own graph at 30 fps; without a fresh frame it repeats the last one
// (black before the first). Built by build-native.sh; started by session.sh.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <spa/param/buffers.h>

#define WIDTH 1280
#define HEIGHT 720
#define FPS 30
#define FRAME_SIZE (WIDTH * HEIGHT * 3 / 2)

static struct {
    struct pw_main_loop *loop;
    struct pw_stream *stream;
    struct spa_source *timer;
    const char *state_path;
    pthread_mutex_t lock;
    unsigned char *latest; // last complete frame (I420)
    unsigned char *incoming;
    atomic_bool streaming;
    bool have_frame;
    uint64_t seq;
} C = {.lock = PTHREAD_MUTEX_INITIALIZER};

static void write_state(const char *state)
{
    if (!C.state_path)
        return;
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s.new", C.state_path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    fprintf(f, "%s\n", state);
    fclose(f);
    rename(tmp, C.state_path);
}

// ---- frames from the app ----------------------------------------------------------------

static bool read_full(int fd, void *buf, size_t size)
{
    unsigned char *p = buf;
    while (size > 0) {
        ssize_t n = read(fd, p, size);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        p += n;
        size -= (size_t)n;
    }
    return true;
}

static void *reader(void *arg)
{
    const char *path = arg;
    // O_RDWR: never EOF when the app closes its end, and opening does not wait for a writer.
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "archdroid-camera: open %s: %s\n", path, strerror(errno));
        return NULL;
    }
    for (;;) {
        // Resynchronise on the magic: a frame cut short by an app restart must not shift the rest.
        unsigned char b;
        int matched = 0;
        while (matched < 4) {
            if (!read_full(fd, &b, 1))
                return NULL;
            matched = (b == "ADCF"[matched]) ? matched + 1 : (b == 'A');
        }
        uint32_t size;
        if (!read_full(fd, &size, sizeof(size)))
            return NULL;
        if (size != FRAME_SIZE) {
            fprintf(stderr, "archdroid-camera: unexpected frame size %u\n", size);
            continue;
        }
        if (!read_full(fd, C.incoming, FRAME_SIZE))
            return NULL;
        pthread_mutex_lock(&C.lock);
        unsigned char *t = C.latest;
        C.latest = C.incoming;
        C.incoming = t;
        C.have_frame = true;
        pthread_mutex_unlock(&C.lock);
    }
}

// ---- PipeWire node ----------------------------------------------------------------------

static void on_process(void *data)
{
    (void)data;
    struct pw_buffer *b = pw_stream_dequeue_buffer(C.stream);
    if (!b)
        return;
    struct spa_buffer *buf = b->buffer;
    struct spa_data *d = &buf->datas[0];
    if (!d->data || d->maxsize < FRAME_SIZE) {
        pw_stream_queue_buffer(C.stream, b);
        return;
    }
    pthread_mutex_lock(&C.lock);
    if (C.have_frame) {
        memcpy(d->data, C.latest, FRAME_SIZE);
    } else { // black: Y 16, chroma 128
        memset(d->data, 16, WIDTH * HEIGHT);
        memset((unsigned char *)d->data + WIDTH * HEIGHT, 128, FRAME_SIZE - WIDTH * HEIGHT);
    }
    pthread_mutex_unlock(&C.lock);
    d->chunk->offset = 0;
    d->chunk->stride = WIDTH;
    d->chunk->size = FRAME_SIZE;
    // Timestamps (PipeWire clock = CLOCK_MONOTONIC): without them every buffer carries the same
    // time and synchronised sinks (Kamoso's viewfinder and recorder) drop all but the first frames.
    struct spa_meta_header *h = spa_buffer_find_meta_data(buf, SPA_META_Header, sizeof(*h));
    if (h) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        h->pts = (int64_t)now.tv_sec * SPA_NSEC_PER_SEC + now.tv_nsec;
        h->flags = 0;
        h->offset = 0;
        h->seq = C.seq++;
        h->dts_offset = 0;
    }
    pw_stream_queue_buffer(C.stream, b);
}

static void on_timeout(void *data, uint64_t expirations)
{
    (void)data;
    (void)expirations;
    if (atomic_load(&C.streaming))
        pw_stream_trigger_process(C.stream);
}

static void on_state_changed(void *data, enum pw_stream_state old, enum pw_stream_state state, const char *error)
{
    (void)data;
    (void)old;
    bool on = state == PW_STREAM_STATE_STREAMING;
    fprintf(stderr, "archdroid-camera: %s%s%s\n", pw_stream_state_as_string(state), error ? ": " : "", error ? error : "");
    atomic_store(&C.streaming, on);
    write_state(on ? "on" : "off");
    if (!on) {
        pthread_mutex_lock(&C.lock);
        C.have_frame = false; // never show a stale picture when the camera comes back
        pthread_mutex_unlock(&C.lock);
    }
    struct timespec value = {0, on ? 1 : 0}, interval = {0, on ? 1000000000L / FPS : 0};
    pw_loop_update_timer(pw_main_loop_get_loop(C.loop), C.timer, &value, &interval, false);
}

static void on_param_changed(void *data, uint32_t id, const struct spa_pod *param)
{
    (void)data;
    if (id != SPA_PARAM_Format || !param)
        return;
    uint8_t buffer[1024];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    const struct spa_pod *params[2];
    params[0] = spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
        SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 8),
        SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
        SPA_PARAM_BUFFERS_size, SPA_POD_Int(FRAME_SIZE),
        SPA_PARAM_BUFFERS_stride, SPA_POD_Int(WIDTH),
        SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_MemPtr) | (1 << SPA_DATA_MemFd)));
    params[1] = spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
        SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
        SPA_PARAM_META_size, SPA_POD_Int(sizeof(struct spa_meta_header)));
    pw_stream_update_params(C.stream, params, 2);
}

static const struct pw_stream_events stream_events = {
    PW_VERSION_STREAM_EVENTS,
    .state_changed = on_state_changed,
    .param_changed = on_param_changed,
    .process = on_process,
};

static void on_signal(void *data, int signal_number)
{
    (void)signal_number;
    pw_main_loop_quit(data);
}

int main(int argc, char *argv[])
{
    const char *fifo = getenv("ARCHDROID_CAMERA_FIFO");
    C.state_path = getenv("ARCHDROID_CAMERA_STATE");
    const char *name = getenv("ARCHDROID_CAMERA_NAME"), *description = getenv("ARCHDROID_CAMERA_DESCRIPTION");
    if (!name || !*name)
        name = "archdroid-camera";
    if (!description || !*description)
        description = "Fotocamera Android";
    if (!fifo || !*fifo) {
        fprintf(stderr, "archdroid-camera: ARCHDROID_CAMERA_FIFO not set\n");
        return 2;
    }
    if (mkfifo(fifo, 0600) < 0 && errno != EEXIST) {
        fprintf(stderr, "archdroid-camera: mkfifo %s: %s\n", fifo, strerror(errno));
        return 3;
    }
    C.latest = malloc(FRAME_SIZE);
    C.incoming = malloc(FRAME_SIZE);
    if (!C.latest || !C.incoming)
        return 4;
    write_state("off");
    pthread_t thread;
    pthread_create(&thread, NULL, reader, (void *)fifo);
    pthread_detach(thread);

    pw_init(&argc, &argv);
    C.loop = pw_main_loop_new(NULL);
    struct pw_loop *loop = pw_main_loop_get_loop(C.loop);
    pw_loop_add_signal(loop, SIGINT, on_signal, C.loop);
    pw_loop_add_signal(loop, SIGTERM, on_signal, C.loop);
    C.timer = pw_loop_add_timer(loop, on_timeout, NULL);
    C.stream = pw_stream_new_simple(loop, name,
        pw_properties_new(PW_KEY_MEDIA_CLASS, "Video/Source", PW_KEY_MEDIA_ROLE, "Camera",
            PW_KEY_NODE_NAME, name, PW_KEY_NODE_DESCRIPTION, description,
            PW_KEY_MEDIA_CATEGORY, "Capture", NULL),
        &stream_events, NULL);

    uint8_t buffer[1024];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    const struct spa_pod *params[1];
    params[0] = spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
        SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
        SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
        SPA_FORMAT_VIDEO_format, SPA_POD_Id(SPA_VIDEO_FORMAT_I420),
        SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&SPA_RECTANGLE(WIDTH, HEIGHT)),
        SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&SPA_FRACTION(FPS, 1)));
    if (pw_stream_connect(C.stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
            PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS, params, 1) < 0) {
        fprintf(stderr, "archdroid-camera: cannot connect the stream\n");
        return 5;
    }
    fprintf(stderr, "archdroid-camera: node %s (%s) ready, frames from %s\n", name, description, fifo);
    pw_main_loop_run(C.loop);
    write_state("off");
    pw_stream_destroy(C.stream);
    pw_main_loop_destroy(C.loop);
    pw_deinit();
    return 0;
}
