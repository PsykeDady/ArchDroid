// ArchDroid: can the GPU draw into memory that the processor reads? (run by session.sh)
//
// KWin draws on the GPU only when this passes: OpenGL on Vulkan (GALLIUM_DRIVER=zink, Turnip),
// a buffer from /dev/dma_heap/system (udmabuf-shim.c), and every pixel correct when read back.
// Without GALLIUM_DRIVER it tests the software renderer the same way.
// Build: gcc -O2 -o gpu-probe gpu-probe.c -lEGL -lGLESv2
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <time.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define FOURCC(a, b, c, d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define DRM_FORMAT_ABGR8888 FOURCC('A', 'B', '2', '4')

static void die(const char *msg)
{
    printf("PROBE_FAIL %s (egl 0x%x gl 0x%x)\n", msg, eglGetError(), glGetError());
    exit(1);
}

static GLuint program(void)
{
    const char *vs = "attribute vec2 p; void main(){ gl_Position = vec4(p, 0.0, 1.0); }";
    const char *fs = "precision mediump float; void main(){ gl_FragColor = vec4(0.0, 1.0, 0.0, 1.0); }";
    GLuint prog = glCreateProgram();
    const char *src[2] = {vs, fs};
    GLenum type[2] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};
    for (int i = 0; i < 2; i++) {
        GLuint s = glCreateShader(type[i]);
        glShaderSource(s, 1, &src[i], NULL);
        glCompileShader(s);
        glAttachShader(prog, s);
    }
    glBindAttribLocation(prog, 0, "p");
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok)
        die("link");
    return prog;
}

static void draw(GLuint prog, int w, int h)
{
    static const float tri[] = {-1, -1, 3, -1, -1, 3};
    glViewport(0, 0, w, h);
    glClearColor(1, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(prog);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, tri);
    glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glFinish();
}

int main(void)
{
    PFNEGLQUERYDEVICESEXTPROC queryDevices = (void *)eglGetProcAddress("eglQueryDevicesEXT");
    PFNEGLQUERYDEVICESTRINGEXTPROC queryDeviceString = (void *)eglGetProcAddress("eglQueryDeviceStringEXT");
    PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatformDisplay = (void *)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (!queryDevices || !queryDeviceString || !getPlatformDisplay)
        die("EGL device extensions missing");
    EGLDeviceEXT devices[16];
    EGLint n = 0;
    queryDevices(16, devices, &n);
    EGLDeviceEXT sw = NULL;
    for (int i = 0; i < n; i++) {
        const char *ext = queryDeviceString(devices[i], EGL_EXTENSIONS);
        printf("device %d: %s\n", i, ext ? ext : "(null)");
        if (ext && strstr(ext, "EGL_MESA_device_software"))
            sw = devices[i];
    }
    if (!sw)
        die("no EGL_MESA_device_software device");
    EGLDisplay dpy = getPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, sw, NULL);
    if (!eglInitialize(dpy, NULL, NULL))
        die("eglInitialize");
    const char *dext = eglQueryString(dpy, EGL_EXTENSIONS);
    int canImport = strstr(dext, "EGL_EXT_image_dma_buf_import") != NULL;
    printf("dma_buf_import=%d surfaceless_ctx=%d\n", canImport, strstr(dext, "EGL_KHR_surfaceless_context") != NULL);
    eglBindAPI(EGL_OPENGL_ES_API);
    const EGLint ctxAttr[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ctxAttr);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx))
        die("context");
    printf("renderer: %s\n", glGetString(GL_RENDERER));

    const int w = 3008, h = 1920;
    GLuint prog = program();
    GLuint rb, fbo;
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA4, w, h);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    draw(prog, w, h);
    uint8_t px[4];
    glReadPixels(w / 2, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    printf("JIT_DRAW_OK pixel=%u,%u,%u,%u\n", px[0], px[1], px[2], px[3]);

    int heap = open("/dev/dma_heap/system", O_RDONLY | O_CLOEXEC);
    if (heap < 0)
        die("open dma_heap");
    if (!canImport)
        die("display lacks EGL_EXT_image_dma_buf_import");
    const int stride = w * 4, size = stride * h;
    struct dma_heap_allocation_data create = {.len = (size + 4095) & ~4095, .fd_flags = O_RDWR | O_CLOEXEC};
    if (ioctl(heap, DMA_HEAP_IOCTL_ALLOC, &create) != 0)
        die("DMA_HEAP_IOCTL_ALLOC");
    int dmabuf = create.fd;
    uint32_t *cpu = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, dmabuf, 0);
    if (cpu == MAP_FAILED)
        die("mmap dma-buf");
    const EGLint imgAttr[] = {
        EGL_WIDTH, w, EGL_HEIGHT, h, EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_ABGR8888,
        EGL_DMA_BUF_PLANE0_FD_EXT, dmabuf, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
        EGL_DMA_BUF_PLANE0_PITCH_EXT, stride, EGL_NONE};
    PFNEGLCREATEIMAGEKHRPROC createImage = (void *)eglGetProcAddress("eglCreateImageKHR");
    PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC rbStorage = (void *)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
    EGLImageKHR img = createImage(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, imgAttr);
    if (img == EGL_NO_IMAGE_KHR)
        die("eglCreateImageKHR(dma-buf)");
    GLuint rb2, fbo2;
    glGenRenderbuffers(1, &rb2);
    glBindRenderbuffer(GL_RENDERBUFFER, rb2);
    rbStorage(GL_RENDERBUFFER, img);
    glGenFramebuffers(1, &fbo2);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo2);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb2);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        die("dma-buf framebuffer incomplete");
    draw(prog, w, h);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < 10; i++)
        draw(prog, w, h);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("full-screen draw + finish: %.2f ms\n", ((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6) / 10);
    // Coherent memory? Buffer in the processor's cache, GPU draws, read again without sync.
    // The last megabyte certainly was in the cache.
    int stale = 0;
    for (int round = 0; round < 8; round++) {
        const uint32_t want = round & 1 ? 0xff0000ffu : 0xffff0000u; // red : blue
        for (int i = 0; i < w * h; i++)
            (void)((volatile uint32_t *)cpu)[i];
        glClearColor(round & 1, 0, !(round & 1), 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glFinish();
        for (int i = w * h - 1; i >= 0; i--)
            stale += ((volatile uint32_t *)cpu)[i] != want;
    }
    printf("stale pixels without sync: %d\n", stale);
    if (!stale)
        printf("COHERENT\n");
    draw(prog, w, h);
    struct dma_buf_sync sync = {.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ};
    printf("sync=%d\n", ioctl(dmabuf, DMA_BUF_IOCTL_SYNC, &sync));
    int bad = 0;
    for (int i = 0; i < w * h; i++)
        bad += cpu[i] != 0xff00ff00;
    printf("wrong pixels: %d of %d\n", bad, w * h);
    uint8_t *p = (uint8_t *)&cpu[(h / 2) * w + w / 2];
    printf("cpu view of imported buffer: %u,%u,%u,%u\n", p[0], p[1], p[2], p[3]);
    if (!bad)
        printf("DMABUF_IMPORT_OK\n");
    else
        die("rendered pixels not visible to the CPU");
    return 0;
}
