// ArchDroid: answers the one question Valve's Steam client asks lsof (steam-shim.c redirects it):
//     lsof -P -F upnR -i TCP@127.0.0.1:PORT      "which process owns this local connection?"
// The client shows its windows only when the connection comes from its own browser. The real lsof
// reads /proc/net/tcp, which Android denies. This one looks at the sockets themselves: it borrows
// each socket of the user's processes (pidfd_getfd) and compares the addresses. The answer is
// the true owner, or none (exit 1).
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

typedef struct {
    char ip[INET6_ADDRSTRLEN];
    int port;
} address;

static int decode(const struct sockaddr_storage *from, address *to)
{
    if (from->ss_family == AF_INET) {
        const struct sockaddr_in *in = (const void *)from;
        to->port = ntohs(in->sin_port);
        return inet_ntop(AF_INET, &in->sin_addr, to->ip, sizeof(to->ip)) != NULL;
    }
    if (from->ss_family == AF_INET6) {
        const struct sockaddr_in6 *in = (const void *)from;
        to->port = ntohs(in->sin6_port);
        if (IN6_IS_ADDR_V4MAPPED(&in->sin6_addr))
            return inet_ntop(AF_INET, &in->sin6_addr.s6_addr[12], to->ip, sizeof(to->ip)) != NULL;
        return inet_ntop(AF_INET6, &in->sin6_addr, to->ip, sizeof(to->ip)) != NULL;
    }
    return 0;
}

static const char *host(const char *ip) // lsof prints names
{
    return strcmp(ip, "127.0.0.1") ? ip : "localhost";
}

static int is_steam(int pid)
{
    char path[64], name[32] = "";
    snprintf(path, sizeof(path), "/proc/%d/comm", pid);
    FILE *file = fopen(path, "re");
    if (!file)
        return 0;
    if (!fgets(name, sizeof(name), file))
        *name = 0;
    fclose(file);
    return !strncmp(name, "steam", 5);
}

static int owner_found; // the process on the wanted side of the connection

static int parent_of(int pid)
{
    char path[64], line[256];
    int parent = 0;
    snprintf(path, sizeof(path), "/proc/%d/status", pid);
    FILE *file = fopen(path, "re");
    while (file && fgets(line, sizeof(line), file))
        if (sscanf(line, "PPid: %d", &parent) == 1)
            break;
    if (file)
        fclose(file);
    return parent;
}

static int show_process(int pid, const address *wanted)
{
    char path[320], target[64];
    snprintf(path, sizeof(path), "/proc/%d/fd", pid);
    DIR *dir = opendir(path);
    if (!dir)
        return 0;
    int found = 0, process = (int)syscall(SYS_pidfd_open, pid, 0);
    for (struct dirent *entry; process >= 0 && (entry = readdir(dir));) {
        snprintf(path, sizeof(path), "/proc/%d/fd/%s", pid, entry->d_name);
        ssize_t length = readlink(path, target, sizeof(target) - 1);
        if (length < 7 || strncmp(target, "socket:", 7))
            continue;
        int fd = (int)syscall(SYS_pidfd_getfd, process, atoi(entry->d_name), 0);
        if (fd < 0)
            continue;
        struct sockaddr_storage local, remote;
        socklen_t local_size = sizeof(local), remote_size = sizeof(remote), type_size = sizeof(int);
        address from, to;
        int type = 0;
        int usable = !getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &type_size) && type == SOCK_STREAM
            && !getsockname(fd, (void *)&local, &local_size) && decode(&local, &from);
        int connected = usable && !getpeername(fd, (void *)&remote, &remote_size) && decode(&remote, &to);
        close(fd);
        if (!usable || !((from.port == wanted->port && !strcmp(from.ip, wanted->ip))
                         || (connected && to.port == wanted->port && !strcmp(to.ip, wanted->ip))))
            continue;
        if (!found++) // Android runs all of ArchDroid as one user; only its processes can be read
            printf("p%d\nR%d\nu%d\n", pid, parent_of(pid), (int)getuid());
        if (connected)
            printf("n%s:%d->%s:%d\n", host(from.ip), from.port, host(to.ip), to.port);
        else
            printf("n%s:%d\n", host(from.ip), from.port);
        if (from.port == wanted->port)
            owner_found = 1;
    }
    if (process >= 0)
        close(process);
    closedir(dir);
    return found;
}

int main(int argc, char **argv)
{
    address wanted = {.port = 0};
    for (int i = 1; i < argc; i++)
        if (sscanf(argv[i], "TCP@%45[0-9.]:%d", wanted.ip, &wanted.port) == 2)
            break;
    int found = 0;
    // A full search takes seconds under PRoot: Steam's own processes first, then all others.
    for (int steam = 1; steam >= 0 && wanted.port && !owner_found; steam--) {
        DIR *proc = opendir("/proc");
        for (struct dirent *entry; proc && !owner_found && (entry = readdir(proc));) {
            int pid = atoi(entry->d_name);
            if (pid > 0 && is_steam(pid) == steam)
                found += show_process(pid, &wanted);
        }
        if (proc)
            closedir(proc);
    }
    return found ? 0 : 1;
}
