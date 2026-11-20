#include "contract.h"
#include "cli.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
typedef HMODULE Library;
static Library open_library(const char *path) { return LoadLibraryA(path); }
static void *find_symbol(Library lib, const char *name) {
    FARPROC symbol = GetProcAddress(lib, name);
    void *result = NULL;
    memcpy(&result, &symbol, sizeof result);
    return result;
}
static void close_library(Library lib) { FreeLibrary(lib); }
static const char *paths[] = {".\\impl1.dll", ".\\impl2.dll"};
#else
#include <dlfcn.h>
typedef void *Library;
static Library open_library(const char *path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
static void *find_symbol(Library lib, const char *name) { return dlsym(lib, name); }
static void close_library(Library lib) { dlclose(lib); }
static const char *paths[] = {"./libimpl1.so", "./libimpl2.so"};
#endif

typedef struct {
    Library library;
    DerivativeFn derivative;
    GCFFn gcf;
} API;

static int load_api(int index, API *api) {
    API next = {0};
    next.library = open_library(paths[index]);
    if (!next.library) { fprintf(stderr, "Cannot load %s\n", paths[index]); return -1; }
    void *symbol = find_symbol(next.library, "Derivative");
    if (!symbol) goto missing;
    memcpy(&next.derivative, &symbol, sizeof next.derivative);
    symbol = find_symbol(next.library, "GCF");
    if (!symbol) goto missing;
    memcpy(&next.gcf, &symbol, sizeof next.gcf);
    *api = next;
    return 0;
missing:
    fprintf(stderr, "Missing required symbol in %s\n", paths[index]);
    close_library(next.library);
    return -1;
}

int main(void) {
    API api;
    int index = 0;
    if (load_api(index, &api) != 0) return 1;
    puts("Program 2: libraries loaded at run time");
    puts("Current implementation: 1");
    print_help();
    for (;;) {
        Command cmd;
        int result = read_command(&cmd);
        if (result == 0) break;
        if (result < 0) { fputs("Invalid command or arguments\n", stderr); continue; }
        if (cmd.command == 0) {
            API next;
            if (load_api(1 - index, &next) != 0) continue;
            close_library(api.library);
            api = next;
            index = 1 - index;
            printf("Current implementation: %d\n", index + 1);
        } else if (cmd.command == 1) {
            printf("Derivative = %.9g\n", api.derivative(cmd.a, cmd.delta));
        } else {
            printf("GCF = %d\n", api.gcf(cmd.x, cmd.y));
        }
    }
    close_library(api.library);
    return 0;
}
