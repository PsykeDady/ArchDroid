/* Minimal EGL/GLES pbuffer render-and-readback probe for Zink. */
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>

static void fail(const char *where) {
  fprintf(stderr, "%s: EGL error 0x%04x\n", where, eglGetError());
  exit(1);
}

int main(void) {
  EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  EGLint major, minor, n;
  EGLConfig cfg;
  EGLContext ctx;
  EGLSurface surface;
  const EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                          EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                          EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                          EGL_BLUE_SIZE, 8, EGL_NONE};
  const EGLint pbuffer[] = {EGL_WIDTH, 4, EGL_HEIGHT, 4, EGL_NONE};
  const EGLint context[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  unsigned char pixel[4] = {0};

  if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &major, &minor)) fail("eglInitialize");
  if (!eglChooseConfig(dpy, attrs, &cfg, 1, &n) || n != 1) fail("eglChooseConfig");
  if (!eglBindAPI(EGL_OPENGL_ES_API)) fail("eglBindAPI");
  surface = eglCreatePbufferSurface(dpy, cfg, pbuffer);
  if (surface == EGL_NO_SURFACE) fail("eglCreatePbufferSurface");
  ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, context);
  if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, surface, surface, ctx)) fail("eglMakeCurrent");

  glClearColor(0.125f, 0.5f, 0.875f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  glFinish();
  glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
  printf("EGL %d.%d vendor=%s\n", major, minor, eglQueryString(dpy, EGL_VENDOR));
  printf("GL_VENDOR=%s\nGL_RENDERER=%s\nGL_VERSION=%s\n",
         glGetString(GL_VENDOR), glGetString(GL_RENDERER), glGetString(GL_VERSION));
  printf("READBACK_RGBA=%u,%u,%u,%u\n", pixel[0], pixel[1], pixel[2], pixel[3]);
  eglDestroySurface(dpy, surface);
  eglDestroyContext(dpy, ctx);
  eglTerminate(dpy);
  return (pixel[0] > 25 && pixel[0] < 40 && pixel[1] > 120 && pixel[1] < 135 &&
          pixel[2] > 215 && pixel[2] < 230 && pixel[3] == 255) ? 0 : 2;
}
