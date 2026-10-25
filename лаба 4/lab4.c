#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { REQUEST_NUMBER = 1, REQUEST_END = 2 };
enum { REPLY_CONTINUE = 1, REPLY_STOP = 2, REPLY_ERROR = 3 };

typedef struct {
    sem_t request_ready;
    sem_t reply_ready;
    long long number;
    int request;
    int reply;
} Mailbox;

static int wait_sem(sem_t *sem) {
    while (sem_wait(sem) == -1) {
        if (errno != EINTR) return -1;
    }
    return 0;
}

/* Timed waits also detect an unexpectedly terminated child. */
static int wait_reply(Mailbox *box, pid_t child, int *reaped, int *status) {
    for (;;) {
        struct timespec until;
        if (clock_gettime(CLOCK_REALTIME, &until) == -1) return -1;
        until.tv_sec += 1;
        if (sem_timedwait(&box->reply_ready, &until) == 0) return 0;
        if (errno == EINTR) continue;
        if (errno != ETIMEDOUT) return -1;
        pid_t result = waitpid(child, status, WNOHANG);
        if (result == child) { *reaped = 1; errno = ECHILD; return -1; }
        if (result == -1) return -1;
    }
}

static int is_prime(long long n) {
    if (n < 2) return 0;
    if (n == 2) return 1;
    if (n % 2 == 0) return 0;
    for (long long d = 3; d <= n / d; d += 2)
        if (n % d == 0) return 0;
    return 1;
}

static int parse_number(const char *start, size_t len, long long *number) {
    if (memchr(start, '\0', len) || len == SIZE_MAX) return -1;
    char *line = malloc(len + 1);
    if (!line) return -1;
    memcpy(line, start, len);
    line[len] = '\0';
    char *end;
    errno = 0;
    long long value = strtoll(line, &end, 10);
    while (*end == ' ' || *end == '\t' || *end == '\r') ++end;
    int valid = end != line && *end == '\0' && errno != ERANGE;
    if (valid) *number = value;
    free(line);
    return valid ? 0 : -1;
}

static void child_run(Mailbox *box) {
    for (;;) {
        if (wait_sem(&box->request_ready) == -1) _exit(3);
        if (box->request == REQUEST_END) _exit(0);
        if (box->request != REQUEST_NUMBER) _exit(3);
        long long n = box->number;
        if (n < 0 || is_prime(n)) {
            box->reply = REPLY_STOP;
            if (sem_post(&box->reply_ready) == -1) _exit(3);
            _exit(0);
        }
        if (n > 1) {
            if (dprintf(STDOUT_FILENO, "%lld\n", n) < 0) {
                box->reply = REPLY_ERROR;
                if (sem_post(&box->reply_ready) == -1) _exit(3);
                _exit(3);
            }
        }
        box->reply = REPLY_CONTINUE;
        if (sem_post(&box->reply_ready) == -1) _exit(3);
    }
}

static int send_number(Mailbox *box, pid_t child, long long number,
                       int *reaped, int *status) {
    box->number = number;
    box->request = REQUEST_NUMBER;
    if (sem_post(&box->request_ready) == -1) return -1;
    if (wait_reply(box, child, reaped, status) == -1) return -1;
    if (box->reply == REPLY_ERROR) { errno = EIO; return -1; }
    return box->reply;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s INPUT_FILE\n", argv[0]);
        return 1;
    }
    int input_fd = open(argv[1], O_RDONLY);
    if (input_fd == -1) { perror("open input"); return 1; }
    struct stat st;
    if (fstat(input_fd, &st) == -1 || st.st_size < 0) {
        perror("fstat input"); close(input_fd); return 1;
    }
    size_t size = (size_t)st.st_size;
    if ((off_t)size != st.st_size) {
        fprintf(stderr, "Input file is too large for this process\n");
        close(input_fd); return 1;
    }
    const char *data = NULL;
    if (size) {
        data = mmap(NULL, size, PROT_READ, MAP_PRIVATE, input_fd, 0);
        if (data == MAP_FAILED) { perror("mmap input"); close(input_fd); return 1; }
    }
    if (close(input_fd) == -1) { perror("close input"); if (size) munmap((void *)data, size); return 1; }

    char template[] = "/tmp/lab4-map-XXXXXX";
    int map_fd = mkstemp(template);
    if (map_fd == -1) { perror("mkstemp"); if (size) munmap((void *)data, size); return 1; }
    if (unlink(template) == -1) { perror("unlink map file"); close(map_fd); if (size) munmap((void *)data, size); return 1; }
    if (ftruncate(map_fd, (off_t)sizeof(Mailbox)) == -1) {
        perror("ftruncate"); close(map_fd); if (size) munmap((void *)data, size); return 1;
    }
    Mailbox *box = mmap(NULL, sizeof(*box), PROT_READ | PROT_WRITE, MAP_SHARED, map_fd, 0);
    if (box == MAP_FAILED) { perror("mmap mailbox"); close(map_fd); if (size) munmap((void *)data, size); return 1; }
    if (close(map_fd) == -1) {
        perror("close map file"); munmap(box, sizeof(*box));
        if (size) munmap((void *)data, size);
        return 1;
    }
    memset(box, 0, sizeof(*box));
    if (sem_init(&box->request_ready, 1, 0) == -1) {
        perror("sem_init request"); munmap(box, sizeof(*box)); if (size) munmap((void *)data, size); return 1;
    }
    if (sem_init(&box->reply_ready, 1, 0) == -1) {
        perror("sem_init reply"); sem_destroy(&box->request_ready);
        munmap(box, sizeof(*box)); if (size) munmap((void *)data, size); return 1;
    }
    pid_t child = fork();
    if (child == -1) {
        perror("fork"); sem_destroy(&box->reply_ready); sem_destroy(&box->request_ready);
        munmap(box, sizeof(*box)); if (size) munmap((void *)data, size); return 1;
    }
    if (child == 0) {
        if (size && munmap((void *)data, size) == -1) _exit(3);
        child_run(box);
    }

    int error = 0, stopped = 0, reaped = 0, status = 0;
    size_t pos = 0, line_no = 0;
    while (pos < size && !stopped) {
        size_t start = pos;
        while (pos < size && data[pos] != '\n') ++pos;
        size_t len = pos - start;
        if (pos < size) ++pos;
        ++line_no;
        long long number;
        if (parse_number(data + start, len, &number) == -1) {
            fprintf(stderr, "Invalid integer on line %zu\n", line_no);
            error = 1; break;
        }
        int reply = send_number(box, child, number, &reaped, &status);
        if (reply == -1) { perror("child communication"); error = 1; break; }
        if (reply == REPLY_STOP) stopped = 1;
    }
    if (!stopped && !reaped) {
        box->request = REQUEST_END;
        if (sem_post(&box->request_ready) == -1) { perror("sem_post end"); error = 1; }
    }
    if (!reaped) {
        while (waitpid(child, &status, 0) == -1) {
            if (errno == EINTR) continue;
            perror("waitpid"); error = 1; break;
        }
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "Child exited abnormally\n"); error = 1;
    }
    if (sem_destroy(&box->reply_ready) == -1) { perror("sem_destroy reply"); error = 1; }
    if (sem_destroy(&box->request_ready) == -1) { perror("sem_destroy request"); error = 1; }
    if (munmap(box, sizeof(*box)) == -1) { perror("munmap mailbox"); error = 1; }
    if (size && munmap((void *)data, size) == -1) { perror("munmap input"); error = 1; }
    return error ? 1 : 0;
}
