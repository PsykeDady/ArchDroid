// ArchDroid: keep the nested KWin window as large as the X root of display :1.
// Termux:X11 resizes the X root when the tablet rotates, but there is no window
// manager on :1, so KWin's X11-windowed output would keep its start-up size.
// KWin resizes its output on ConfigureNotify of its window (updateSize), so
// resizing the top-level windows to the root size is enough.
// Build: gcc -O2 -o archdroid-fit archdroid-fit.c -lX11
#include <X11/Xlib.h>
#include <stdio.h>
#include <unistd.h>

static int ignore(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

static void fit(Display *d, Window root, unsigned w, unsigned h) {
    Window r, parent, *children = NULL;
    unsigned n = 0;
    if (!XQueryTree(d, root, &r, &parent, &children, &n)) return;
    for (unsigned i = 0; i < n; i++) {
        XWindowAttributes a;
        if (!XGetWindowAttributes(d, children[i], &a) || a.map_state != IsViewable || a.override_redirect) continue;
        if (a.x != 0 || a.y != 0 || (unsigned)a.width != w || (unsigned)a.height != h) {
            XMoveResizeWindow(d, children[i], 0, 0, w, h);
            printf("archdroid-fit: window 0x%lx %dx%d -> %ux%u\n", children[i], a.width, a.height, w, h);
        }
    }
    if (children) XFree(children);
    XSync(d, False);
}

int main(void) {
    Display *d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "archdroid-fit: cannot open display\n"); return 1; }
    XSetErrorHandler(ignore);
    Window root = DefaultRootWindow(d);
    unsigned last_w = 0, last_h = 0;
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (;;) {
        Window r;
        int x, y;
        unsigned w, h, border, depth;
        if (!XGetGeometry(d, root, &r, &x, &y, &w, &h, &border, &depth)) return 2;
        if (w != last_w || h != last_h) printf("archdroid-fit: root %ux%u\n", w, h);
        last_w = w; last_h = h;
        fit(d, root, w, h);  // also catches windows mapped after a resize
        usleep(500000);
    }
}
