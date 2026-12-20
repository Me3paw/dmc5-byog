#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is_wineserver(void) {
    const char *program = getprogname();
    return program && (strcmp(program, "wineserver") == 0 || strcmp(program, "libwineserver.so") == 0);
}

char *realpath(const char *path, char *resolved) {
    const char *server = getenv("HOM25_SERVER_EXE");
    if (server && !resolved && strcmp(path, "/proc/self/exe") == 0 && is_wineserver()) {
        fprintf(stderr, "HOM25 wineserver uses %s to locate NLS data\n", server);
        return strdup(server);
    }
    char *(*next)(const char *, char *) = dlsym(RTLD_NEXT, "realpath");
    if (next) return next(path, resolved);
    errno = ENOSYS;
    return NULL;
}

int open(const char *path, int flags, ...) {
    int (*next)(const char *, int, ...) = dlsym(RTLD_NEXT, "open");
    if (!next) {
        errno = ENOSYS;
        return -1;
    }
    mode_t mode = 0;
    if ((flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, mode_t);
        va_end(args);
    }
    int fd = next(path, flags, mode);
    if (fd >= 0 && strstr(path, "/l_intl.nls") && is_wineserver()) {
        fprintf(stderr, "HOM25 wineserver opened %s\n", path);
    }
    return fd;
}
