#include "ipc.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

volatile sig_atomic_t stopped;

static void stop(int sig)
{
    stopped = sig;
}

int setup(int server)
{
    struct sigaction action = {.sa_handler = stop};
    if (sigemptyset(&action.sa_mask) < 0 ||
        sigaction(SIGINT, &action, NULL) < 0 ||
        sigaction(SIGTERM, &action, NULL) < 0 ||
        signal(SIGPIPE, SIG_IGN) == SIG_ERR)
        return -1;

    char dir[PATH_SIZE];
    snprintf(dir, sizeof(dir), "/tmp/mai-chat-%lu", (unsigned long)getuid());
    if (server && mkdir(dir, 0700) < 0 && errno != EEXIST)
        return -1;

    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (fd < 0)
        return -1;

    struct stat info;
    if (fstat(fd, &info) < 0 || info.st_uid != getuid() || (info.st_mode & 077)) {
        close(fd);
        errno = EACCES;
        return -1;
    }
    return fd;
}

void pipe_names(pid_t pid, char *request, char *reply)
{
    snprintf(request, PATH_SIZE, "in-%ld", (long)pid);
    snprintf(reply, PATH_SIZE, "out-%ld", (long)pid);
}

int valid_name(const char *name)
{
    if (!*name || strlen(name) >= NAME_SIZE)
        return 0;
    for (; *name; ++name) {
        unsigned char c = *name;
        if (c < 128 && !isalnum(c) && c != '_' && c != '-')
            return 0;
    }
    return 1;
}
