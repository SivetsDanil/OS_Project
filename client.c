#include "ipc.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int receive(int fd, int *connected)
{
    char text[4096];
    ssize_t n = read(fd, text, sizeof(text));
    if (n < 0 && (errno == EINTR || errno == EAGAIN))
        return 1;
    if (n < 0) {
        perror("read");
        return -1;
    }
    if (!n)
        return *connected ? 0 : -1;
    size_t skip = 0;
    if (!*connected) {
        if (text[0] != '+') {
            fwrite(text + 1, 1, n - 1, stderr);
            return -1;
        }
        *connected = 1;
        skip = 1;
    }
    size_t len = (size_t)n - skip;
    return fwrite(text + skip, 1, len, stdout) == len ? 1 : -1;
}

static int session(int request, int reply)
{
    struct pollfd fds[] = {{reply, POLLIN, 0}, {-1, POLLIN, 0}};
    int connected = 0;
    char input[LINE_SIZE];
    ssize_t pos = 0, length = 0;
    char line[LINE_SIZE] = "";
    size_t used = 0;
    int pending = 0;
    int done = 0;

    while (!stopped) {
        while (!pending && pos < length) {
            char c = input[pos++];
            if (c != '\n') {
                if (c != '\r' && used < sizeof(line))
                    line[used++] = c;
            } else if (used == sizeof(line)) {
                puts("Слишком длинная команда.");
                used = 0;
            } else if (used) {
                line[used] = '\0';
                pending = 1;
            }
        }
        if (connected && !done) {
            fds[1].fd = pending ? request : STDIN_FILENO;
            fds[1].events = pending ? POLLOUT : POLLIN;
        } else {
            fds[1].fd = -1;
        }
        int ready = poll(fds, 2, connected ? -1 : 5000);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            return 1;
        }
        if (!ready) {
            fprintf(stderr, "Сервер не ответил на запрос входа.\n");
            return 1;
        }
        if (fds[0].revents) {
            int result = receive(reply, &connected);
            if (result <= 0)
                return result < 0;
        }
        if (!fds[1].revents)
            continue;
        if (pending) {
            if (write(request, line, sizeof(line)) != sizeof(line)) {
                if (errno == EINTR || errno == EAGAIN)
                    continue;
                perror("write");
                return 1;
            }
            done = !strcmp(line, "quit");
            if (done)
                pos = length;
            pending = 0;
            used = 0;
            continue;
        }

        pos = 0;
        length = read(STDIN_FILENO, input, sizeof(input));
        if (length < 0) {
            if (errno == EINTR)
                continue;
            perror("read");
            return 1;
        }
        if (!length) {
            if (used) {
                input[0] = '\n';
                length = 1;
            } else {
                strcpy(line, "quit");
                pending = 1;
            }
        }
    }
    return 0;
}

static int connect_server(int dir, int server, const Login *login)
{
    char request[PATH_SIZE], reply[PATH_SIZE];
    pipe_names(login->pid, request, reply);
    if (mkfifoat(dir, request, 0600) < 0) {
        perror("mkfifoat");
        return 1;
    }
    if (mkfifoat(dir, reply, 0600) < 0) {
        perror("mkfifoat");
        unlinkat(dir, request, 0);
        return 1;
    }

    int out = openat(dir, request, O_RDWR | O_NONBLOCK);
    int in = openat(dir, reply, O_RDONLY | O_NONBLOCK);
    int status = 1;
    if (out < 0 || in < 0 || write(server, login, sizeof(*login)) != sizeof(*login))
        perror("Подключение");
    else
        status = session(out, in);

    if (in >= 0)
        close(in);
    if (out >= 0)
        close(out);
    unlinkat(dir, request, 0);
    unlinkat(dir, reply, 0);
    return status;
}

int main(int argc, char **argv)
{
    setbuf(stdin, NULL);
    setbuf(stdout, NULL);
    char input[LINE_SIZE];
    const char *name = argv[1];
    if (argc == 1) {
        printf("Логин: ");
        if (!fgets(input, sizeof(input), stdin))
            return 1;
        input[strcspn(input, "\r\n")] = '\0';
        name = input;
    }
    if (argc > 2 || !valid_name(name)) {
        fprintf(stderr, "Логин: буквы, цифры, дефис или подчёркивание, до 31 байта.\n");
        return 1;
    }

    int dir = setup(0);
    if (dir < 0) {
        perror("Запустите сервер");
        return 1;
    }
    int server = openat(dir, CONNECT, O_WRONLY | O_NONBLOCK | O_NOFOLLOW);
    if (server < 0) {
        perror("Сервер недоступен");
        close(dir);
        return 1;
    }
    Login login = {.pid = getpid()};
    memcpy(login.name, name, strlen(name) + 1);
    int status = connect_server(dir, server, &login);
    close(server);
    close(dir);
    return status;
}
