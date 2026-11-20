#ifndef CLI_H
#define CLI_H

#include <math.h>
#include <stdio.h>

typedef struct {
    int command;
    float a, delta;
    int x, y;
} Command;

/* Returns 1 for a complete command, 0 for EOF, -1 for invalid input. */
static int read_command(Command *out) {
    char line[256], extra;
    if (!fgets(line, sizeof line, stdin)) return feof(stdin) ? 0 : -1;
    int complete = 0;
    for (size_t i = 0; line[i]; ++i) if (line[i] == '\n') complete = 1;
    if (!complete && !feof(stdin)) {
        int ch;
        while ((ch = getchar()) != '\n' && ch != EOF) {}
        return -1;
    }
    if (sscanf(line, " %d", &out->command) != 1) return -1;
    if (out->command == 0)
        return sscanf(line, " %d %c", &out->command, &extra) == 1 ? 1 : -1;
    if (out->command == 1)
        return sscanf(line, " %d %f %f %c", &out->command, &out->a,
                      &out->delta, &extra) == 3 &&
               isfinite(out->a) && isfinite(out->delta) && out->delta != 0.0f ? 1 : -1;
    if (out->command == 2)
        return sscanf(line, " %d %d %d %c", &out->command, &out->x,
                      &out->y, &extra) == 3 && out->x > 0 && out->y > 0 ? 1 : -1;
    return -1;
}

static void print_help(void) {
    puts("Commands: 1 A deltaX (cos derivative); 2 A B (GCF); 0 (switch in program 2). Ctrl+D to exit.");
}

#endif
