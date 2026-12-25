#include "history.h"

#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void format_message(char *line, int live, const char *date, const char *from,
                           const char *to, const char *text)
{
    snprintf(line, RECORD_SIZE, "%s[%s] %s -> %s: %s\n",
             live ? "Новое " : "", date, from, to, text);
}

int save_message(int fd, const char *from, const char *to, const char *text, char *line)
{
    time_t now = time(NULL);
    struct tm local;
    char date[32];
    if (!localtime_r(&now, &local) ||
        !strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", &local))
        return -1;

    char record[RECORD_SIZE];
    int n = snprintf(record, sizeof(record), "%s\t%s\t%s\t%s\n", date, from, to, text);
    if (n < 0 || n >= (int)sizeof(record) || write(fd, record, n) != n)
        return -1;
    format_message(line, 1, date, from, to, text);
    return 0;
}

int start_history(History *h, const char *peer, const char *pattern)
{
    h->file = fopen(HISTORY_FILE, "r");
    if (!h->file)
        return -1;
    struct stat info;
    if (fstat(fileno(h->file), &info) < 0) {
        fclose(h->file);
        h->file = NULL;
        return -1;
    }
    h->remaining = info.st_size;
    h->count = 0;
    snprintf(h->peer, sizeof(h->peer), "%s", peer);
    snprintf(h->pattern, sizeof(h->pattern), "%s", pattern);
    return 0;
}

int read_history(History *h, const char *login, char *line)
{
    char record[RECORD_SIZE];
    for (int i = 0; i < 64 && h->remaining > 0; ++i) {
        if (!fgets(record, sizeof(record), h->file))
            return -1;
        size_t len = strlen(record);
        h->remaining -= (off_t)len;
        if (!len || record[len - 1] != '\n')
            continue;

        char *rest;
        char *date = strtok_r(record, "\t", &rest);
        char *from = strtok_r(NULL, "\t", &rest);
        char *to = strtok_r(NULL, "\t", &rest);
        char *text = strtok_r(NULL, "\n", &rest);
        if (!date || !from || !to || !text)
            continue;

        const char *peer;
        if (!strcmp(login, from))
            peer = to;
        else if (!strcmp(login, to))
            peer = from;
        else
            continue;

        if (strcmp(h->peer, "*") && strcmp(h->peer, peer))
            continue;
        if (!strstr(text, h->pattern))
            continue;

        format_message(line, 0, date, from, to, text);
        ++h->count;
        return 1;
    }

    if (h->remaining > 0)
        return 0;
    snprintf(line, RECORD_SIZE, "Найдено: %ld\n", h->count);
    fclose(h->file);
    h->file = NULL;
    return 1;
}
