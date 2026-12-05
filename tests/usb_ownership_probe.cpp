// SPDX-License-Identifier: MPL-2.0
#include "nbt/usb/ownership.hpp"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

static int child(const char *self, const char *mode) {
    const pid_t pid = fork();
    if (!pid) {
#ifdef __QNX__
        execl("/proc/boot/usb-ownership-probe-qnx", self, mode, static_cast<char *>(NULL));
#else
        execlp(self, self, mode, static_cast<char *>(NULL));
#endif
        _exit(100 + errno);
    }
    int status = 0;
    if (pid <= 0 || waitpid(pid, &status, 0) != pid) {
        return 126;
    }
    if (mode[0] == 'k' && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL) {
        return 0;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 126;
}
int main(int argc, char **argv) {
    nbt::usb::Ownership owner;
    if (argc == 2) {
        if (argv[1][0] == 'c' || argv[1][0] == 'k') {
            if (!owner.acquire()) {
                return 1;
            }
            if (argv[1][0] == 'k') {
                owner.markAccessoryApp();
                kill(getpid(), SIGKILL);
            }
            _exit(0); // no destructor: the kernel must release ownership
        }
        return owner.acquire() == (argv[1][0] == 'f') ? 0 : 1;
    }
    if (!owner.acquire()) {
        printf("FAIL USB ownership unavailable without a competing owner (errno %d)\n", errno);

        return 1;
    }
    nbt::usb::Ownership other;
    if (other.acquire() || child(argv[0], "busy")) {
        puts("FAIL USB lease exclusion");
        return 2;
    }
    owner.release();
    if (child(argv[0], "free") || !other.acquire()) {
        puts("FAIL USB lease handoff");
        return 3;
    }
    other.release();
    if (child(argv[0], "crash") || !owner.acquire()) {
        puts("FAIL USB lease crash recovery");
        return 4;
    }
    owner.release();
    if (child(argv[0], "killed") || !owner.acquire() || !owner.takeAccessoryApp() ||
        owner.takeAccessoryApp()) {
        puts("FAIL USB lease SIGKILL recovery");
        return 5;
    }
    owner.release();
    puts("USB ownership: PASS");
    return 0;
}
