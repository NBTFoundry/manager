// SPDX-License-Identifier: MPL-2.0
// Thread snapshot of the HMI process for the debug log on Linux (hmi_threads.hpp): each thread's
// name, state, CPU time and kernel wait point, from /proc/self/task.
#ifdef __linux__
#include "hmi_threads.hpp"

#include "nbt/log.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <unistd.h>

namespace nbt {
namespace plugin {
namespace {

bool readText(const char *tid, const char *what, char *out, size_t size) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/task/%.16s/%s", tid, what);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    const ssize_t got = read(fd, out, size - 1);
    close(fd);
    out[got > 0 ? got : 0] = 0;
    return got > 0;
}

} // namespace

void nameThread(const char *name) {
    (void)prctl(PR_SET_NAME, name, 0, 0, 0); // cut to 15 characters
}

void logHmiThreads(const char *why) {
    if (!nbt_log_enabled()) {
        return;
    }
    DIR *tasks = opendir("/proc/self/task");
    if (!tasks) {
        nbt_logf("hmi threads (%s): cannot read them (errno %d)", why, errno);
        return;
    }
    nbt_logf("hmi threads (%s): pid %d", why, static_cast<int>(getpid()));
    unsigned count = 0;
    while (struct dirent *entry = readdir(tasks)) {
        char stat[512], wait[64] = "";
        if (entry->d_name[0] < '0' || entry->d_name[0] > '9' ||
            !readText(entry->d_name, "stat", stat, sizeof(stat))) {
            continue;
        }
        // "tid (name) state ppid ...": the name may hold spaces and brackets.
        char *name = strchr(stat, '(');
        char *after = strrchr(stat, ')');
        char state = '?';
        unsigned long user = 0, system = 0;
        if (!name || !after ||
            sscanf(after + 1, " %c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &state, &user,
                   &system) < 3) {
            continue;
        }
        *after = 0;
        (void)readText(entry->d_name, "wchan", wait, sizeof(wait));
        ++count;
        nbt_logf("tid %s '%.15s' %c cpu %lu ticks wait %.40s", entry->d_name, name + 1, state,
                 user + system, wait[0] ? wait : "-");
    }
    closedir(tasks);
    nbt_logf("hmi threads (%s): %u threads", why, count);
}

} // namespace plugin
} // namespace nbt
#endif
