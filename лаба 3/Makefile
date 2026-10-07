CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic

all: gauss

gauss: gauss.c
	$(CC) $(CFLAGS) $< -o $@ -pthread -lm

clean:
	rm -f gauss

.PHONY: all clean
