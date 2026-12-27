// Stand-in for the Android app on archdroid-display's socket (guest-side test).
// Usage: display-test-client SOCKET W H SECONDS OUT.rgba
// Sends "size W H", acknowledges every frame, and after SECONDS copies the last
// frame file to OUT.rgba (raw RGBA, W*H*4). Prints frame count, rate and frames per second of run.
#define _GNU_SOURCE
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    if (argc != 6) {
        fprintf(stderr, "usage: %s SOCKET W H SECONDS OUT.rgba\n", argv[0]);
        return 2;
    }
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", argv[1]);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        perror("connect");
        return 1;
    }
    char dir[256];
    snprintf(dir, sizeof(dir), "%s", argv[1]);
    *strrchr(dir, '/') = 0;
    dprintf(fd, "size %s %s\n", argv[2], argv[3]);
    double end = now() + atof(argv[4]), first = 0;
    char buf[4096], last[128] = "";
    size_t len = 0;
    unsigned frames = 0, w = 0, h = 0, per_second[120] = {0};
    double start_time = now();
    while (now() < end) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        if (poll(&p, 1, 200) <= 0)
            continue;
        ssize_t n = read(fd, buf + len, sizeof(buf) - 1 - len);
        if (n <= 0)
            break;
        len += (size_t)n;
        buf[len] = 0;
        char *start = buf, *nl;
        while ((nl = strchr(start, '\n'))) {
            *nl = 0;
            unsigned seq;
            char name[128];
            if (sscanf(start, "frame %u %u %u %127s", &seq, &w, &h, name) == 4) {
                if (!frames)
                    first = now();
                frames++;
                per_second[(int)(now() - start_time) % 120]++;
                snprintf(last, sizeof(last), "%s", name);
                dprintf(fd, "ack %u\n", seq);
            }
            start = nl + 1;
        }
        len -= (size_t)(start - buf);
        memmove(buf, start, len);
    }
    printf("frames=%u size=%ux%u fps=%.1f file=%s\n", frames, w, h, frames > 1 ? (frames - 1) / (now() - first) : 0.0, last);
    printf("per second:");
    for (int i = 0; i < 120 && i < atoi(argv[4]); i++)
        printf(" %u", per_second[i]);
    puts("");
    if (!*last)
        return 1;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, last);
    int in = open(path, O_RDONLY), out = open(argv[5], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    ssize_t n;
    while (in >= 0 && out >= 0 && (n = read(in, buf, sizeof(buf))) > 0)
        if (write(out, buf, (size_t)n) != n)
            return 1;
    return 0;
}
