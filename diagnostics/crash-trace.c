#define _GNU_SOURCE
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>
#include <stdlib.h>
static void trace(int sig) {
    void *frames[64];
    const char msg[] = "ARCHDROID diagnostic crash stack\n";
    write(2, msg, sizeof(msg)-1);
    int n = backtrace(frames, 64);
    backtrace_symbols_fd(frames, n, 2);
    _exit(128 + sig);
}
__attribute__((constructor)) static void install(void) {
    signal(SIGSEGV, trace);
    signal(SIGILL, trace);
    signal(SIGABRT, trace);
}
