#include "contract.h"
#include "cli.h"
#include <stdio.h>

int main(void) {
    puts("Program 1: implementation 1 linked at build time");
    print_help();
    for (;;) {
        Command cmd;
        int result = read_command(&cmd);
        if (result == 0) return 0;
        if (result < 0) { fputs("Invalid command or arguments\n", stderr); continue; }
        if (cmd.command == 0) { fputs("Switching is available in program 2\n", stderr); continue; }
        if (cmd.command == 1) printf("Derivative = %.9g\n", Derivative(cmd.a, cmd.delta));
        else printf("GCF = %d\n", GCF(cmd.x, cmd.y));
    }
}
