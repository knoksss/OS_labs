CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic

all: libimpl1.so libimpl2.so program1 program2

libimpl1.so: impl1.c contract.h
	$(CC) $(CFLAGS) -fPIC -shared impl1.c -o $@ -lm

libimpl2.so: impl2.c contract.h
	$(CC) $(CFLAGS) -fPIC -shared impl2.c -o $@ -lm

program1: linked.c cli.h contract.h libimpl1.so
	$(CC) $(CFLAGS) linked.c -L. -limpl1 -Wl,-rpath,'$$ORIGIN' -o $@ -lm

program2: runtime.c cli.h contract.h
	$(CC) $(CFLAGS) runtime.c -o $@ -ldl -lm

clean:
	rm -f libimpl1.so libimpl2.so program1 program2

.PHONY: all clean
