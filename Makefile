CC = gcc
CPPFLAGS = -D_POSIX_C_SOURCE=200809L
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic

.PHONY: all test clean

all: server client

server: server.c history.c history.h ipc.c ipc.h
	$(CC) $(CPPFLAGS) $(CFLAGS) server.c history.c ipc.c -o $@

client: client.c ipc.c ipc.h
	$(CC) $(CPPFLAGS) $(CFLAGS) client.c ipc.c -o $@

test: all
	python3 test.py

clean:
	rm -f server client
