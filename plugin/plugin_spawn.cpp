// SPDX-License-Identifier: MPL-2.0
#include "plugin_spawn.hpp"

#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#ifdef __QNX__
#include <spawn.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>
#endif

namespace nbt {
namespace plugin {

#ifdef __QNX__

pid_t pluginSpawn(const char *path, const int fds[3], char *const argv[], char *const env[],
                  bool detached) {
    struct inheritance inherit;
    memset(&inherit, 0, sizeof(inherit));
    inherit.flags = SPAWN_SETSIGDEF | SPAWN_SETSIGMASK;
    if (detached) {
        inherit.flags |= SPAWN_NOZOMBIE | SPAWN_SETGROUP;
        inherit.pgroup = SPAWN_NEWPGROUP;
    }
    sigfillset(&inherit.sigdefault);
    sigemptyset(&inherit.sigmask);
    return spawn(path, 3, fds, &inherit, argv, env);
}

#else

namespace {

/* Linux keeps an ended child until its parent asks. iDrive never asks for ours,
 * so the detached ones are reaped here, at each start: at most a few at once. */
const int kDetachedMax = 16;
pid_t detachedPids[kDetachedMax];

void reapDetached() {
    for (int i = 0; i < kDetachedMax; ++i) {
        if (detachedPids[i] > 0) {
            const pid_t got = waitpid(detachedPids[i], NULL, WNOHANG);
            if (got == detachedPids[i] || (got < 0 && errno == ECHILD)) {
                detachedPids[i] = 0;
            }
        }
    }
}

void remember(pid_t pid) {
    for (int i = 0; i < kDetachedMax; ++i) {
        if (!detachedPids[i]) {
            detachedPids[i] = pid;
            return;
        }
    }
}

/* One past the highest open descriptor, and some for those iDrive's other
 * threads open meanwhile. */
int descriptorLimit() {
    int highest = 255;
    if (DIR *open = opendir("/proc/self/fd")) {
        while (struct dirent *entry = readdir(open)) {
            const int fd = atoi(entry->d_name);
            highest = fd > highest ? fd : highest;
        }
        closedir(open);
    }
    return highest + 65;
}

/* The child, in the parent's memory until it runs the program: system calls
 * only, and nothing written but `*error`. */
__attribute__((noinline, noreturn)) void runChild(const char *path, const int *high,
                                                  char *const argv[], char *const env[],
                                                  bool detached, int limit, volatile int *error) {
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = SIG_DFL;
    for (int number = 1; number < NSIG; ++number) {
        (void)sigaction(number, &action, NULL); // SIGKILL and SIGSTOP refuse
    }
    if (detached) {
        (void)setpgid(0, 0);
    }
    bool ok = true;
    for (int i = 0; i < 3 && ok; ++i) {
        ok = dup2(high[i], i) == i;
    }
    if (ok) {
        // QNX's spawn() passes the mapped descriptors only: iDrive's stay iDrive's.
        for (int fd = 3; fd < limit; ++fd) {
            (void)close(fd);
        }
        sigset_t none;
        sigemptyset(&none);
        (void)sigprocmask(SIG_SETMASK, &none, NULL);
        (void)execve(path, argv, env);
    }
    *error = errno;
    _exit(127);
}

} // namespace

pid_t pluginSpawn(const char *path, const int fds[3], char *const argv[], char *const env[],
                  bool detached) {
    reapDetached();
    // Above 2 first: a descriptor given twice, or one that is itself 0 to 2,
    // must not be replaced before it is copied.
    int high[3] = {-1, -1, -1};
    bool ok = true;
    for (int i = 0; i < 3 && ok; ++i) {
        high[i] = fcntl(fds[i], F_DUPFD_CLOEXEC, 3);
        ok = high[i] >= 0;
    }
    volatile int error = ok ? 0 : errno;
    pid_t pid = -1;
    if (ok) {
        const int limit = descriptorLimit();
        // No handler of iDrive's may run in the child: it shares iDrive's memory.
        sigset_t every, before;
        sigfillset(&every);
        (void)pthread_sigmask(SIG_SETMASK, &every, &before);
        pid = vfork(); // stops this thread only, until the program runs
        if (!pid) {
            runChild(path, high, argv, env, detached, limit, &error);
        }
        if (pid < 0) {
            error = errno;
        }
        (void)pthread_sigmask(SIG_SETMASK, &before, NULL);
    }
    for (int i = 0; i < 3; ++i) {
        if (high[i] >= 0) {
            (void)close(high[i]);
        }
    }
    if (error) {
        if (pid > 0) {
            (void)waitpid(pid, NULL, 0); // it ended at once
        }
        errno = error;
        return -1;
    }
    if (detached) {
        remember(pid);
    }
    return pid;
}

#endif

} // namespace plugin
} // namespace nbt
