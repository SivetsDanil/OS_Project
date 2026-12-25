#ifndef HISTORY_H
#define HISTORY_H

#include "ipc.h"
#include <stdio.h>

#define HISTORY_FILE "history.tsv"
#define RECORD_SIZE (LINE_SIZE + 2 * NAME_SIZE + 64)

typedef struct {
    FILE *file;
    off_t remaining;
    char peer[NAME_SIZE];
    char pattern[LINE_SIZE];
    long count;
} History;

int save_message(int fd, const char *from, const char *to, const char *text, char *line);
int start_history(History *h, const char *peer, const char *pattern);
int read_history(History *h, const char *login, char *line);

#endif
