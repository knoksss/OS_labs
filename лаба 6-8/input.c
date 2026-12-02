#include "input.h"
#include "protocol.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void free_command(Command *command) {
    free(command->text);
    free(command->pattern);
    free(command);
}

static int parse_id(const char *word, int *id) {
    if (!word || !*word) return 0;
    char *end;
    errno = 0;
    long value = strtol(word, &end, 10);
    if (errno || *end || value < INT_MIN || value > INT_MAX) return 0;
    *id = (int)value;
    return 1;
}

static char *read_string(void) {
    char *line = NULL;
    size_t capacity = 0;
    ssize_t n = getline(&line, &capacity, stdin);
    if (n > 0 && line[n - 1] == '\n') --n;
    if (n > 0 && line[n - 1] == '\r') --n;
    if (n < 0 || n > MAX_LENGTH) {
        free(line);
        return NULL;
    }
    for (ssize_t i = 0; i < n; ++i) {
        if (!isalnum((unsigned char)line[i])) {
            free(line);
            return NULL;
        }
    }
    line[n] = '\0';
    return line;
}

static CommandType parse_command(char *line, Command *command) {
    const char *spaces = " \t\r\n";
    char *name = strtok(line, spaces);
    char *id = strtok(NULL, spaces);
    char *parent = strtok(NULL, spaces);
    if (strtok(NULL, spaces)) return INVALID;
    if (!name) return INVALID;
    if (!id && !strcmp(name, "exit")) return QUIT;
    if (!id && !strcmp(name, "pingall")) return PING_ALL;
    if (!parse_id(id, &command->id)) return INVALID;
    if (!strcmp(name, "create")) {
        int ignored;
        if (parent && !parse_id(parent, &ignored)) return INVALID;
        return CREATE_NODE;
    }
    if (parent) return INVALID;
    if (!strcmp(name, "remove")) return REMOVE_NODE;
    if (strcmp(name, "exec")) return INVALID;
    command->text = read_string();
    command->pattern = read_string();
    return SEARCH;
}

// Ввод может блокироваться на getline. По каналу передаём владение командой
// основному потоку, который продолжает принимать результаты от узлов.
void *read_commands(void *arg) {
    int fd = *(int *)arg;
    char *line = NULL;
    size_t capacity = 0;
    for (;;) {
        bool eof = getline(&line, &capacity, stdin) < 0;
        if (!eof && line[strspn(line, " \t\r\n")] == '\0') continue;
        Command *command = calloc(1, sizeof *command);
        if (!command) {
            perror("calloc");
            break;
        }
        command->type = eof ? QUIT : parse_command(line, command);
        bool quit = command->type == QUIT;
        ssize_t written;
        do {
            written = write(fd, &command, sizeof command);
        } while (written < 0 && errno == EINTR);
        if (written != sizeof command) {
            free_command(command);
            break;
        }
        if (quit) break;
    }
    free(line);
    close(fd);
    return NULL;
}
