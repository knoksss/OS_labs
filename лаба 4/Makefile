CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic

all: lab4

lab4: lab4.c
	$(CC) $(CFLAGS) $< -o $@ -pthread

clean:
	rm -f lab4

.PHONY: all clean
