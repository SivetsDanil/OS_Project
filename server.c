#include "history.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_USERS 32

typedef struct {
    char name[NAME_SIZE];
    int in, out;
    History history;
    char pending[RECORD_SIZE];
} User;

static User users[MAX_USERS];
static int log_fd;

static const char help[] =
    "users                    кто в сети\n"
    "send ЛОГИН ТЕКСТ         отправить сообщение\n"
    "history [ЛОГИН]          все свои сообщения или один диалог\n"
    "search ЛОГИН ТЕКСТ       найти фразу в диалоге\n"
    "search * ТЕКСТ           искать во всех своих диалогах\n"
    "help                     подсказка\n"
    "quit                     выйти\n";

static User *find_user(const char *name)
{
    for (int i = 0; i < MAX_USERS; ++i) {
        if (!strcmp(users[i].name, name))
            return &users[i];
    }
    return NULL;
}

static void disconnect(User *user)
{
    if (user->history.file)
        fclose(user->history.file);
    close(user->in);
    close(user->out);
    *user = (User){0};
}

static int flush_reply(User *user)
{
    size_t n = strlen(user->pending);
    if (write(user->out, user->pending, n) == (ssize_t)n) {
        user->pending[0] = '\0';
        return 0;
    }
    if (errno == EAGAIN || errno == EINTR)
        return 0;
    disconnect(user);
    return -1;
}

static void reply(User *user, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(user->pending, sizeof(user->pending), format, args);
    va_end(args);
    flush_reply(user);
}

static void connect_user(int dir, int fd)
{
    Login login;
    if (read(fd, &login, sizeof(login)) != sizeof(login) || login.pid <= 0)
        return;
    login.name[NAME_SIZE - 1] = '\0';

    char request[PATH_SIZE], response[PATH_SIZE];
    pipe_names(login.pid, request, response);
    int in = openat(dir, request, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
    if (in < 0)
        return;
    int out = openat(dir, response, O_WRONLY | O_NONBLOCK | O_NOFOLLOW);
    if (out < 0) {
        close(in);
        return;
    }
    unlinkat(dir, request, 0);
    unlinkat(dir, response, 0);

    User *slot = find_user("");
    const char *error = NULL;
    if (!valid_name(login.name))
        error = "-Неверный логин.\n";
    else if (find_user(login.name))
        error = "-Логин уже занят.\n";
    else if (!slot)
        error = "-Сервер заполнен.\n";

    if (error) {
        if (write(out, error, strlen(error)) < 0)
            perror("write");
        close(in);
        close(out);
        return;
    }
    slot->in = in;
    slot->out = out;
    snprintf(slot->name, sizeof(slot->name), "%s", login.name);
    reply(slot, "+Вход: %s\n%s", slot->name, help);
}

static void send_message(User *sender, const char *name, const char *text)
{
    User *recipient = find_user(name);
    if (!recipient) {
        reply(sender, "Нет в сети: %s\n", name);
        return;
    }
    if (recipient == sender) {
        reply(sender, "Укажите логин другого пользователя.\n");
        return;
    }
    if (recipient->pending[0]) {
        reply(sender, "Получатель занят, повторите отправку позже.\n");
        return;
    }

    if (save_message(log_fd, sender->name, name, text, recipient->pending) < 0) {
        reply(sender, "Ошибка записи истории. Сообщение не отправлено.\n");
        return;
    }
    if (flush_reply(recipient) < 0)
        reply(sender, "Получатель отключился. Сообщение осталось в истории.\n");
    else
        reply(sender, "Отправлено: %s\n", name);
}

static void list_users(User *user)
{
    char names[MAX_USERS * NAME_SIZE + 1] = "";
    size_t used = 0;
    for (int i = 0; i < MAX_USERS; ++i) {
        if (users[i].name[0]) {
            size_t len = strlen(users[i].name);
            names[used++] = ' ';
            memcpy(names + used, users[i].name, len);
            used += len;
        }
    }
    reply(user, "В сети:%s\n", names);
}

static void command(User *user)
{
    char line[LINE_SIZE];
    ssize_t n = read(user->in, line, sizeof(line));
    if (n < 0 && (errno == EINTR || errno == EAGAIN))
        return;
    if (n != sizeof(line)) {
        disconnect(user);
        return;
    }
    line[sizeof(line) - 1] = '\0';

    char *rest;
    char *cmd = strtok_r(line, " ", &rest);
    if (!cmd)
        return;
    char *arg = strtok_r(NULL, " ", &rest);
    while (*rest == ' ')
        ++rest;

    if (!strcmp(cmd, "quit") && !arg) {
        disconnect(user);
    } else if (!strcmp(cmd, "users") && !arg) {
        list_users(user);
    } else if (!strcmp(cmd, "help") && !arg) {
        reply(user, "%s", help);
    } else if (!strcmp(cmd, "send") && arg && valid_name(arg) && *rest) {
        send_message(user, arg, rest);
    } else if (!strcmp(cmd, "history") && !*rest && (!arg || valid_name(arg))) {
        if (start_history(&user->history, arg ? arg : "*", "") < 0)
            reply(user, "Не удалось открыть историю.\n");
    } else if (!strcmp(cmd, "search") && arg && *rest && (!strcmp(arg, "*") || valid_name(arg))) {
        if (start_history(&user->history, arg, rest) < 0)
            reply(user, "Не удалось открыть историю.\n");
    } else {
        reply(user, "Проверьте команду. Подсказка: help\n");
    }
}

static void send_history(User *user)
{
    int result = read_history(&user->history, user->name, user->pending);
    if (result > 0) {
        flush_reply(user);
    } else if (result < 0) {
        fclose(user->history.file);
        user->history.file = NULL;
        reply(user, "Ошибка чтения истории.\n");
    }
}

static int serve(int dir, int fd)
{
    struct pollfd fds[MAX_USERS + 1] = {{fd, POLLIN, 0}};
    while (!stopped) {
        for (int i = 0; i < MAX_USERS; ++i) {
            User *user = &users[i];
            int writing = user->history.file || user->pending[0];
            fds[i + 1].fd = !user->name[0] ? -1 : writing ? user->out : user->in;
            fds[i + 1].events = writing ? POLLOUT : POLLIN;
        }
        if (poll(fds, MAX_USERS + 1, 500) < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            return 1;
        }

        for (int i = 0; i < MAX_USERS; ++i) {
            User *user = &users[i];
            short events = fds[i + 1].revents;
            if (!events || !user->name[0])
                continue;
            if (events & (POLLERR | POLLNVAL)) {
                disconnect(user);
            } else if (events & POLLOUT) {
                if (user->pending[0])
                    flush_reply(user);
                else
                    send_history(user);
            } else if (events & POLLIN) {
                if (!user->pending[0])
                    command(user);
            } else if (events & POLLHUP) {
                disconnect(user);
            }
        }
        if (fds[0].revents & POLLIN)
            connect_user(dir, fd);
    }
    return 0;
}

int main(void)
{
    int dir = setup(1);
    if (dir < 0) {
        perror("Каталог каналов");
        return 1;
    }
    if (flock(dir, LOCK_EX | LOCK_NB) < 0) {
        perror("Проверьте, не запущен ли уже сервер");
        close(dir);
        return 1;
    }

    log_fd = open(HISTORY_FILE, O_CREAT | O_WRONLY | O_APPEND | O_NOFOLLOW, 0600);
    if (log_fd < 0) {
        perror(HISTORY_FILE);
        close(dir);
        return 1;
    }
    unlinkat(dir, CONNECT, 0);
    int status = 1;
    if (mkfifoat(dir, CONNECT, 0600) < 0) {
        perror("mkfifoat");
    } else {
        int fd = openat(dir, CONNECT, O_RDWR | O_NONBLOCK);
        if (fd < 0) {
            perror("openat");
        } else {
            puts("Сервер запущен. Для остановки нажмите Ctrl+C.");
            fflush(stdout);
            status = serve(dir, fd);
            close(fd);
        }
        unlinkat(dir, CONNECT, 0);
    }
    for (int i = 0; i < MAX_USERS; ++i) {
        if (users[i].name[0])
            disconnect(&users[i]);
    }
    close(log_fd);
    close(dir);
    return status;
}
