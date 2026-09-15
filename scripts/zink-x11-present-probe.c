/* Diagnostic Xlib/EGL/GLES presentation probe for private Zink. */
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static void egl_fail(const char *step) {
  fprintf(stderr, "FAIL %s EGL=0x%04x\n", step, eglGetError());
  exit(1);
}
static void nap(long ms) { struct timespec t = {ms / 1000, (ms % 1000) * 1000000L}; nanosleep(&t, 0); }

int main(void) {
  Display *x = XOpenDisplay(NULL);
  EGLDisplay e;
  EGLConfig cfg;
  EGLint n, major, minor, native_visual, native_depth, value;
  XVisualInfo templ = {0}, *vi;
  int nvi;
  Colormap cmap;
  XSetWindowAttributes wa;
  Window w;
  EGLSurface s;
  EGLContext c;
  const EGLint choose[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
    EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8,
    EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0, EGL_NONE };
  const EGLint context[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
  if (!x) { fputs("FAIL XOpenDisplay\n", stderr); return 1; }
  e = eglGetDisplay((EGLNativeDisplayType)x);
  if (e == EGL_NO_DISPLAY || !eglInitialize(e, &major, &minor)) egl_fail("eglInitialize");
  if (!eglChooseConfig(e, choose, &cfg, 1, &n) || n != 1) egl_fail("eglChooseConfig");
  if (!eglGetConfigAttrib(e, cfg, EGL_NATIVE_VISUAL_ID, &native_visual) ||
      !eglGetConfigAttrib(e, cfg, EGL_NATIVE_VISUAL_TYPE, &value) ||
      !eglGetConfigAttrib(e, cfg, EGL_BUFFER_SIZE, &native_depth)) egl_fail("eglGetConfigAttrib");
  templ.visualid = native_visual;
  vi = XGetVisualInfo(x, VisualIDMask, &templ, &nvi);
  if (!vi || nvi != 1) { fprintf(stderr, "FAIL XGetVisualInfo visual=0x%x count=%d\n", native_visual, nvi); return 1; }
  cmap = XCreateColormap(x, RootWindow(x, vi->screen), vi->visual, AllocNone);
  wa.colormap = cmap; wa.event_mask = ExposureMask | StructureNotifyMask;
  w = XCreateWindow(x, RootWindow(x, vi->screen), 80, 80, 900, 620, 0, vi->depth,
                    InputOutput, vi->visual, CWColormap | CWEventMask, &wa);
  XStoreName(x, w, "ArchDroid Zink EGL presentation probe");
  XMapRaised(x, w); XSync(x, False);
  if (!eglBindAPI(EGL_OPENGL_ES_API)) egl_fail("eglBindAPI");
  s = eglCreateWindowSurface(e, cfg, (EGLNativeWindowType)w, NULL);
  if (s == EGL_NO_SURFACE) egl_fail("eglCreateWindowSurface");
  c = eglCreateContext(e, cfg, EGL_NO_CONTEXT, context);
  if (c == EGL_NO_CONTEXT) egl_fail("eglCreateContext");
  if (!eglMakeCurrent(e, s, s, c)) egl_fail("eglMakeCurrent");
  printf("X_WINDOW=0x%lx X_VISUAL=0x%x X_DEPTH=%d EGL_NATIVE_VISUAL_TYPE=%d EGL_BUFFER_SIZE=%d\n",
         w,
         native_visual, vi->depth, value, native_depth);
  printf("EGL_VENDOR=%s EGL_VERSION=%s\n", eglQueryString(e, EGL_VENDOR), eglQueryString(e, EGL_VERSION));
  printf("GL_RENDERER=%s\n", glGetString(GL_RENDERER)); fflush(stdout);
  for (int frame = 0; frame < 48; ++frame) {
    float red = (frame & 1) ? 0.9f : 0.05f;
    float blue = (frame & 1) ? 0.1f : 0.9f;
    glViewport(0, 0, 900, 620);
    glClearColor(red, 0.15f, blue, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
    if (!eglSwapBuffers(e, s)) egl_fail("eglSwapBuffers");
    if (!eglQuerySurface(e, s, EGL_WIDTH, &value)) egl_fail("eglQuerySurface");
    printf("SWAP frame=%d surface_width=%d\n", frame, value); fflush(stdout);
    XSync(x, False); nap(500);
  }
  puts("RESULT=0");
  eglDestroySurface(e, s); eglDestroyContext(e, c); eglTerminate(e);
  XDestroyWindow(x, w); XCloseDisplay(x);
  return 0;
}
