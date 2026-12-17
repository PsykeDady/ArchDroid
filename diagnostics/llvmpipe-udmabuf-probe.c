// ArchDroid feasibility probe for KWin 6.8's software render device.
// 1. Opens the EGL device advertising EGL_MESA_device_software (llvmpipe),
//    as KWin's RenderDevice::createSoftwareDevice() does.
// 2. Draws with a shader (forces llvmpipe JIT: SIGILL check).
// 3. If /dev/udmabuf opens (real or udmabuf-shim), allocates a memfd buffer the
//    way KWin's UDmabufAllocator does, imports it with EGL_EXT_image_dma_buf_import,
//    renders into it and checks the pixels through the CPU mapping.
// Build: gcc -O2 -o probe llvmpipe-udmabuf-probe.c -lEGL -lGLESv2
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <fcntl.h>
#include <linux/udmabuf.h>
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

    const int w = 256, h = 256;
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

    int udmabuf = open("/dev/udmabuf", O_RDWR | O_CLOEXEC);
    if (udmabuf < 0) {
        printf("udmabuf: cannot open /dev/udmabuf, skipping import test\n");
        return 0;
    }
    if (!canImport)
        die("display lacks EGL_EXT_image_dma_buf_import");
    const int stride = w * 4, size = stride * h;
    int memfd = memfd_create("probe", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (memfd < 0 || ftruncate(memfd, size) < 0 || fcntl(memfd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_SEAL) != 0)
        die("memfd");
    uint32_t *cpu = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, 0);
    if (cpu == MAP_FAILED)
        die("mmap memfd");
    struct udmabuf_create create = {.memfd = memfd, .flags = UDMABUF_FLAGS_CLOEXEC, .offset = 0, .size = size};
    int dmabuf = ioctl(udmabuf, UDMABUF_CREATE, &create);
    if (dmabuf < 0)
        die("UDMABUF_CREATE");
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
    uint8_t *p = (uint8_t *)&cpu[(h / 2) * w + w / 2];
    printf("cpu view of imported buffer: %u,%u,%u,%u\n", p[0], p[1], p[2], p[3]);
    if (p[1] == 255 && p[0] == 0)
        printf("UDMABUF_IMPORT_OK\n");
    else
        die("rendered pixels not visible in memfd");
    return 0;
}
