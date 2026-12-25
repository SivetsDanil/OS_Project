#ifndef IPC_H
#define IPC_H

#include <signal.h>
#include <sys/types.h>

#define CONNECT "connect"
#define NAME_SIZE 32
#define LINE_SIZE 1024
#define PATH_SIZE 64

typedef struct {
    pid_t pid;
    char name[NAME_SIZE];
} Login;

extern volatile sig_atomic_t stopped;

int setup(int server);
void pipe_names(pid_t pid, char *request, char *reply);
int valid_name(const char *name);

#endif
