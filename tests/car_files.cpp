// SPDX-License-Identifier: MPL-2.0
/* The car's folders, in a folder of the test: what opens /dev/shmem/x or /var/opt/x gets
 * <folder>/dev/shmem/x. The code under test keeps the paths it has in the car. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "car_files.hpp"

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
char folder[256]; // empty: none yet, and the car's paths are absent

template <typename F> F next(const char *name) {
    F function;
    void *const found = dlsym(RTLD_NEXT, name);
    memcpy(&function, &found, sizeof(function));
    return function;
}

struct There {
    char text[512];
    explicit There(const char *path) {
        const bool car = path && (!strncmp(path, "/dev/shmem", 10) ||
                                  !strncmp(path, "/var/opt", 8) || !strncmp(path, "/opt/", 5));
        if (car && !folder[0]) {
            snprintf(text, sizeof(text), "/nowhere%s", path);
        } else {
            snprintf(text, sizeof(text), "%s%s", car ? folder : "", path ? path : "");
        }
    }
};

int opened(const char *name, const char *path, int flags, mode_t mode) {
    return next<int (*)(const char *, int, ...)>(name)(There(path).text, flags, mode);
}
} // namespace

void carFiles(const char *root) {
    snprintf(folder, sizeof(folder), "%s", root);
}

extern "C" {
int open(const char *path, int flags, ...) {
    va_list list;
    va_start(list, flags);
    const mode_t mode = flags & O_CREAT ? va_arg(list, mode_t) : 0;
    va_end(list);
    return opened("open", path, flags, mode);
}
int open64(const char *path, int flags, ...) {
    va_list list;
    va_start(list, flags);
    const mode_t mode = flags & O_CREAT ? va_arg(list, mode_t) : 0;
    va_end(list);
    return opened("open64", path, flags, mode);
}
int lstat(const char *path, struct stat *st) noexcept {
    return next<int (*)(const char *, struct stat *)>("lstat")(There(path).text, st);
}
int stat(const char *path, struct stat *st) noexcept {
    return next<int (*)(const char *, struct stat *)>("stat")(There(path).text, st);
}
int unlink(const char *path) noexcept {
    return next<int (*)(const char *)>("unlink")(There(path).text);
}
int rename(const char *from, const char *to) noexcept {
    return next<int (*)(const char *, const char *)>("rename")(There(from).text, There(to).text);
}
int mkdir(const char *path, mode_t mode) noexcept {
    return next<int (*)(const char *, mode_t)>("mkdir")(There(path).text, mode);
}
int symlink(const char *to, const char *path) noexcept {
    return next<int (*)(const char *, const char *)>("symlink")(to, There(path).text);
}
DIR *opendir(const char *path) {
    return next<DIR *(*)(const char *)>("opendir")(There(path).text);
}
}
