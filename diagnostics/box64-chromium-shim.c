// x86-64 preload for Chromium builds under box64: libc functions that return memory the
// program later frees must allocate with the program's own malloc, not with native glibc's.
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
char *strndup(const char *s, size_t n) { size_t l = strnlen(s, n); char *p = malloc(l + 1); if (p) { memcpy(p, s, l); p[l] = 0; } return p; }
char *strdup(const char *s) { size_t l = strlen(s) + 1; char *p = malloc(l); return p ? memcpy(p, s, l) : 0; }
char *__strdup(const char *s) { return strdup(s); }
int vasprintf(char **out, const char *f, va_list a) { va_list b; va_copy(b, a); int n = vsnprintf(0, 0, f, b); va_end(b); if (n < 0 || !(*out = malloc(n + 1u))) return -1; return vsnprintf(*out, n + 1u, f, a); }
int asprintf(char **out, const char *f, ...) { va_list a; va_start(a, f); int n = vasprintf(out, f, a); va_end(a); return n; }
int __vasprintf_chk(char **out, int flag, const char *f, va_list a) { (void)flag; return vasprintf(out, f, a); }
int __asprintf_chk(char **out, int flag, const char *f, ...) { (void)flag; va_list a; va_start(a, f); int n = vasprintf(out, f, a); va_end(a); return n; }
ssize_t getdelim(char **line, size_t *cap, int d, FILE *f) {
    size_t n = 0; int c;
    if (!line || !cap) { errno = EINVAL; return -1; }
    while ((c = getc(f)) != EOF) {
        if (!*line || n + 2 > *cap) { size_t w = *line && *cap ? *cap * 2 : 128; if (w < n + 2) w = n + 2; char *p = realloc(*line, w); if (!p) return -1; *line = p; *cap = w; }
        (*line)[n++] = (char)c;
        if (c == d) break;
    }
    if (!n) return -1;
    (*line)[n] = 0; return (ssize_t)n;
}
ssize_t getline(char **line, size_t *cap, FILE *f) { return getdelim(line, cap, '\n', f); }
ssize_t __getdelim(char **line, size_t *cap, int d, FILE *f) { return getdelim(line, cap, d, f); }
// GLib calls the writer from native code; box64 does not wrap this callback.
void g_log_set_writer_func(void *f, void *d, void *n) { (void)f; (void)d; (void)n; }
void *g_log_set_default_handler(void *f, void *d) { (void)f; (void)d; return 0; }
// Chromium patches a GtkSettings method with its own x86 function, which native GTK cannot call.
// Without GTK it uses its built-in look.
#include <dlfcn.h>
void *dlopen(const char *file, int mode) {
    static void *(*real)(const char *, int);
    if (file && (strstr(file, "libgtk-3.so") || strstr(file, "libgtk-4.so"))) return 0;
    if (!real) real = (void *(*)(const char *, int))dlsym(RTLD_NEXT, "dlopen");
    return real(file, mode);
}
