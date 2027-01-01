# SPDX-License-Identifier: MPL-2.0
"""A unit in trouble, for the host tests: an LD_PRELOAD library whose calls answer as its would."""
import os
from pathlib import Path
import subprocess

# Calls that answer as a unit in trouble does: a killed child that does not end (inside a driver), a disk
# with FAKE_FREE bytes left, a program whose start takes the milliseconds in the file FAKE_SLOW_SPAWN
# (once), a plugin folder that cannot be put in its place. Outside the manager's code: the code before a
# fix meets them too.
PRELOAD = r'''
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
pid_t waitpid(pid_t pid, int *status, int options) {
    if (getenv("FAKE_UNKILLABLE")) {
        if (options & WNOHANG) return 0;
        for (;;) pause();
    }
    return ((pid_t(*)(pid_t, int *, int))dlsym(RTLD_NEXT, "waitpid"))(pid, status, options);
}
int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
                const posix_spawnattr_t *attributes, char *const argv[], char *const env[]) {
    const char *flag = getenv("FAKE_SLOW_SPAWN");
    FILE *file = flag && strstr(path, "fake_layer_manager") ? fopen(flag, "r") : NULL;
    unsigned ms = 0;
    if (file) {
        if (fscanf(file, "%u", &ms) != 1) ms = 0;
        fclose(file);
        unlink(flag);
        usleep(ms * 1000);
    }
    return ((int (*)(pid_t *, const char *, const posix_spawn_file_actions_t *, const posix_spawnattr_t *,
                     char *const *, char *const *))dlsym(RTLD_NEXT, "posix_spawn"))(
        pid, path, actions, attributes, argv, env);
}
int rename(const char *from, const char *to) {
    const char *name = strrchr(to, '/');
    if (getenv("FAKE_STUCK_PLUGIN") && name && !strcmp(name, "/NbtManager") && !strstr(from, ".old")) {
        errno = EIO;
        return -1;
    }
    return ((int (*)(const char *, const char *))dlsym(RTLD_NEXT, "rename"))(from, to);
}
static int less(int result, struct statvfs *out) {
    if (!result && getenv("FAKE_FREE"))
        out->f_bavail = out->f_bfree = (fsblkcnt_t)atol(getenv("FAKE_FREE")) / out->f_frsize;
    return result;
}
int statvfs(const char *path, struct statvfs *out) {
    return less(((int (*)(const char *, struct statvfs *))dlsym(RTLD_NEXT, "statvfs"))(path, out), out);
}
int fstatvfs(int fd, struct statvfs *out) {
    return less(((int (*)(int, struct statvfs *))dlsym(RTLD_NEXT, "fstatvfs"))(fd, out), out);
}
'''


def preload(folder):
    source, library = Path(folder) / "trouble.c", Path(folder) / "trouble.so"
    source.write_text(PRELOAD)
    subprocess.run(["cc", "-shared", "-fPIC", "-o", str(library), str(source), "-ldl"], check=True)
    runtime = subprocess.run(["cc", "-print-file-name=libasan.so"], capture_output=True, text=True,
                             check=True).stdout.strip()
    return f"{runtime}:{library}" if os.environ.get("NBT_TEST_ASAN") == "1" else str(library)
