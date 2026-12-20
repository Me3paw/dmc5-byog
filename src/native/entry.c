#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <jni.h>
#include <string.h>

typedef void (*WineMain)(int, char **);
static WineMain load(const char *lib) {
    void *h = dlopen(lib, RTLD_NOW);
    if (!h) return NULL;
    return (WineMain)dlsym(h, "__wine_main");
}

int main(int argc, char **argv) {
    const char *runtime = getenv("HOM25_NTDLL");
    if (runtime) {
        fprintf(stderr, "HOM25 launcher entered, ntdll=%s\n", runtime);
        WineMain mainfn = load(runtime);
        if (!mainfn) {
            fprintf(stderr, "%s\n", dlerror());
            return 3;
        }
        fprintf(stderr, "HOM25 __wine_main resolved, program=%s\n", argc > 1 ? argv[1] : "");
        mainfn(argc, argv);
        return 4;
    }
    if (argc == 2 && !strcmp(argv[1], "cpu")) {
        puts("arm64 child alive");
        return 0;
    }
    if (argc != 2) return 2;
    WineMain mainfn = load(argv[1]);
    if (!mainfn) {
        fprintf(stderr, "%s\n", dlerror());
        return 3;
    }
    char *args[] = {argv[0], "--version", NULL};
    mainfn(2, args);
    return 4;
}
