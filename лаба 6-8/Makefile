CC = gcc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic
CPPFLAGS += -D_GNU_SOURCE
LDLIBS += -lzmq -pthread

.PHONY: all setup run clean

all: controller worker

setup: all

controller: controller.c input.c input.h protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ controller.c input.c $(LDLIBS)

worker: worker.c protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ worker.c $(LDLIBS)

run: all
	@./controller

clean:
	rm -f controller worker
