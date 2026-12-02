#ifndef INPUT_H
#define INPUT_H

typedef enum { CREATE_NODE, REMOVE_NODE, SEARCH, PING_ALL, INVALID, QUIT } CommandType;

typedef struct Command {
    CommandType type;
    int id;
    char *text;
    char *pattern;
    struct Command *next;
} Command;

void *read_commands(void *arg);
void free_command(Command *command);

#endif
