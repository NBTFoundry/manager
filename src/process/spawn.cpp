// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/spawn.hpp"

#include "nbt/app_host.h"
#include "nbt/log.h"
#include "nbt/package.h"
#include "nbt/process/host_control.hpp"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#ifdef __QNX__
#include <spawn.h>
#endif
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

namespace {

char selfPath[NBT_PATH_MAX];
char selfRoot[NBT_PATH_MAX];
// How long a start waits for the host to hold its lock (it takes it first).
const unsigned kHostStartMs = 3000;

/* `mode`: 0 --host, 1 --host-auto, 2 --service, 3 --service-auto. */
int startHost(nbt_fs *fs, const char *app, int mode) {
    char name[NBT_ID_MAX + 1];
    nbt::process::spawn::ChildPlan plan;
    if (!fs || !selfPath[0] || !nbt::process::HostControl::validApp(app)) {
        errno = EINVAL;
        return -1;
    }
    memcpy(name, app, strlen(app) + 1);
    nbt::core::Status status = nbt::process::spawn::prepareHost(
        &plan, selfPath, name, (mode & 1) != 0, selfRoot, mode >= 2);
    if (status.ok()) {
        status = nbt::process::spawn::detachStarted(&plan, kHostStartMs);
    }
    if (!status.ok()) {
        errno = status.code();
        return -1;
    }
    return 0;
}

} // namespace

int nbt_app_host_set_self(const char *path, const char *test_root) {
    if (!path || path[0] != '/' || strlen(path) >= sizeof(selfPath) ||
        (test_root && strlen(test_root) >= sizeof(selfRoot))) {
        selfPath[0] = 0;
        return -1;
    }
    memcpy(selfPath, path, strlen(path) + 1);
    if (test_root) {
        memcpy(selfRoot, test_root, strlen(test_root) + 1);
    } else {
        selfRoot[0] = 0;
    }
    return 0;
}

int nbt_app_host_start(nbt_fs *fs, const char *app) {
    return startHost(fs, app, 0);
}

int nbt_app_host_autostart(nbt_fs *fs, const char *app) {
    return startHost(fs, app, 1);
}

int nbt_app_service_start(nbt_fs *fs, const char *app, int automatic) {
    const pid_t running = nbt_app_service_pid(fs, app);
    if (running) {
        return running > 0 ? 0 : -1;
    }
    return startHost(fs, app, automatic ? 3 : 2);
}

namespace nbt {
namespace process {
namespace spawn {
namespace {

/* The manager's debug log for appending, when the plan wants it and it is
 * on (it exists only then), else -1. */
int debugLogFd(const ChildPlan &plan) {
    if (!plan.debugLog) {
        return -1;
    }
    int flags = O_WRONLY | O_APPEND;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    return open(NBT_LOG_PATH, flags);
}

} // namespace

core::Status prepareHost(ChildPlan *plan, char *executable, const char *app, bool automatic,
                         char *testRoot, bool service) {
    if (!plan || !executable || executable[0] != '/' || !app) {
        return core::Status::error(EINVAL, "invalid child plan");
    }
    unsigned count = 0;
    plan->executable = executable;
    plan->arguments[count++] = executable;
    static const char *const modes[2][2] = {{"--host", "--host-auto"},
                                            {"--service", "--service-auto"}};
    plan->arguments[count++] = const_cast<char *>(modes[service][automatic]);
    plan->arguments[count++] = const_cast<char *>(app);
    if (testRoot && testRoot[0]) {
        plan->arguments[count++] = const_cast<char *>("--root");
        plan->arguments[count++] = testRoot;
    }
    plan->arguments[count] = NULL;
    return core::Status();
}

void execChild(const ChildPlan &plan) {
    if (setsid() < 0) {
        _exit(1);
    }
    const pid_t host = fork();
    if (host < 0) {
        _exit(1);
    }
    if (host > 0) {
        _exit(0);
    }
    // Out of 0-2's way first; F_DUPFD's copy is kept on exec.
    const int started = plan.startedFd >= 0 ? fcntl(plan.startedFd, F_DUPFD, kStartedFd + 1) : -1;
    const int null = open("/dev/null", O_RDWR);
    const int log = debugLogFd(plan);
    const int out = log >= 0 ? log : null;
    if ((plan.startedFd >= 0 && started < 0) || null < 0 || dup2(null, 0) < 0 || dup2(out, 1) < 0 ||
        dup2(out, 2) < 0) {
        _exit(1);
    }
    if (log > 2) {
        close(log);
    }
    if (null > 2) {
        close(null);
    }
    if (started >= 0 && (dup2(started, kStartedFd) < 0 || close(started))) {
        _exit(1);
    }
    if (plan.environment) {
        execve(plan.executable, plan.arguments, plan.environment);
    } else {
        execv(plan.executable, plan.arguments);
    }
    _exit(127);
}

#ifdef __QNX__
/* The host as its own session leader on /dev/null, reaped by the system
 * (spawn(): SPAWN_SETSID, SPAWN_NOZOMBIE). QNX 6.5's fork() fails with ENOSYS
 * (89) once the process has a second thread: its libc.so.3 checks
 * _Multi_threaded, and a QNX 6.5 VM returns -1/89. The worker has threads, so
 * the double fork started no host in dev70; spawn() does (dev71). */
core::Status detach(const ChildPlan &plan, pid_t *intermediate) {
    if (!intermediate) {
        return core::Status::error(EINVAL, "invalid child result");
    }
    const int null = open("/dev/null", O_RDWR);
    if (null < 0) {
        return core::Status::fromErrno("cannot open /dev/null for the application host");
    }
    const int log = debugLogFd(plan);
    const int out = log >= 0 ? log : null;
    // spawn() gives the child only these, close-on-exec or not (the QNX 6.5
    // VM: tests/spawn_started_probe.cpp).
    const int fdmap[4] = {null, out, out, plan.startedFd};
    struct inheritance inherit;
    memset(&inherit, 0, sizeof(inherit));
    inherit.flags = SPAWN_SETSID | SPAWN_NOZOMBIE | SPAWN_SETSIGDEF | SPAWN_SETSIGMASK;
    sigfillset(&inherit.sigdefault);
    sigemptyset(&inherit.sigmask);
    char *const empty[] = {NULL};
    char *const *env = plan.environment ? plan.environment : environ ? environ : empty;
    const pid_t host =
        ::spawn(plan.executable, plan.startedFd >= 0 ? 4 : 3, fdmap, &inherit, plan.arguments, env);
    const int error = errno;
    close(null);
    if (log >= 0) {
        close(log);
    }
    if (host < 0) {
        errno = error;
        return core::Status::fromErrno("cannot spawn application host");
    }
    *intermediate = host;
    return core::Status();
}
#else
core::Status detach(const ChildPlan &plan, pid_t *intermediate) {
    if (!intermediate) {
        return core::Status::error(EINVAL, "invalid child result");
    }
    const pid_t child = fork();
    if (child < 0) {
        return core::Status::fromErrno("cannot fork application host");
    }
    if (!child) {
        execChild(plan);
    }
    *intermediate = child;
    int status;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            return core::Status::fromErrno("cannot reap application host launcher");
        }
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status)) {
        return core::Status::error(ECHILD, "application host launcher failed");
    }
    return core::Status();
}

#endif

namespace {

int startedFd = -1;

bool closeOnExec(int fd) {
    const int flags = fcntl(fd, F_GETFD);
    return flags >= 0 && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

uint64_t nowMs() {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<uint64_t>(now.tv_sec) * 1000u +
           static_cast<uint64_t>(now.tv_nsec) / 1000000u;
}

} // namespace

core::Status detachStarted(ChildPlan *plan, unsigned timeoutMs, unsigned *waitedMs) {
    unsigned count = 0;
    while (plan && count < 8 && plan->arguments[count]) {
        ++count;
    }
    int ends[2];
    if (!plan || count + 3 > 8) {
        return core::Status::error(EINVAL, "invalid child plan");
    }
    if (pipe(ends)) {
        return core::Status::fromErrno("cannot make the start pipe");
    }
    if (!closeOnExec(ends[0]) || !closeOnExec(ends[1])) {
        const core::Status failed = core::Status::fromErrno("cannot make the start pipe");
        close(ends[0]);
        close(ends[1]);
        return failed;
    }
    static char option[] = "--started-fd";
    static char number[] = {static_cast<char>('0' + kStartedFd), 0};
    plan->arguments[count] = option;
    plan->arguments[count + 1] = number;
    plan->arguments[count + 2] = NULL;
    plan->startedFd = ends[1];
    pid_t intermediate = 0;
    const core::Status status = detach(*plan, &intermediate);
    close(ends[1]);
    plan->startedFd = -1;
    plan->arguments[count] = NULL;
    const uint64_t begin = nowMs();
    uint64_t waited = 0;
    // Until the child closes its end or ends: read() gives 0 (EOF).
    for (bool open = status.ok(); open;) {
        waited = nowMs() - begin;
        if (waited >= timeoutMs) {
            nbt_logf("%s: not started after %u ms; going on", plan->executable, timeoutMs);
            break;
        }
        struct pollfd wait = {ends[0], POLLIN, 0};
        const int ready = poll(&wait, 1, static_cast<int>(timeoutMs - waited));
        if (ready < 0) {
            open = errno == EINTR;
        } else if (ready > 0) {
            char byte;
            const ssize_t got = read(ends[0], &byte, 1);
            open = got > 0 || (got < 0 && errno == EINTR);
        }
    }
    waited = nowMs() - begin;
    close(ends[0]);
    if (waitedMs) {
        *waitedMs = static_cast<unsigned>(waited);
    }
    return status;
}

void setStarted(int fd) {
    if (fd >= 0 && closeOnExec(fd)) {
        startedFd = fd;
    }
}

void started() {
    if (startedFd >= 0) {
        close(startedFd);
        startedFd = -1;
    }
}

} // namespace spawn
} // namespace process
} // namespace nbt
