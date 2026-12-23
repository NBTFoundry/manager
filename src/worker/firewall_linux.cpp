// SPDX-License-Identifier: MPL-2.0
/* nbt/firewall.h on EntryNav2: iDrive's iptables, asked and changed through the
 * unit's own tool (nbt/worker/iptables.hpp). */
#ifdef NBT_ENTRYNAV2

#include "nbt/core/system.hpp"
#include "nbt/core/unique_fd.hpp"
#include "nbt/firewall.h"
#include "nbt/log.h"
#include "nbt/process/child_spawn.hpp"
#include "nbt/worker/iptables.hpp"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace nbt {
namespace worker {
namespace {

const char kTool[] = "/usr/sbin/xtables-multi";
const int kToolMs = 3000;
const size_t kListingMax = 64u * 1024u;
const size_t kChangeMax = 2048;

uint64_t now() {
    const core::Result<uint64_t> ms = core::monotonicMs();
    return ms.ok() ? ms.value() : 0;
}

bool ownPipe(core::UniqueFd (&ends)[2]) {
    int fds[2];
    if (pipe(fds)) {
        return false;
    }
    ends[0].reset(fds[0]);
    ends[1].reset(fds[1]);
    return !fcntl(fds[0], F_SETFD, FD_CLOEXEC) && !fcntl(fds[1], F_SETFD, FD_CLOEXEC);
}

/* The tool with `input` on its standard input (at most a pipe's buffer), what
 * it printed in `output`. True: it ended with 0 within kToolMs. */
bool runTool(char *const argv[], const char *input, char *output, size_t size) {
    core::UniqueFd in[2], out[2];
    if (!ownPipe(in) || !ownPipe(out)) {
        return false;
    }
    const size_t length = strlen(input);
    if (write(in[1].get(), input, length) != static_cast<ssize_t>(length)) {
        return false;
    }
    in[1].reset();
    const int fds[3] = {in[0].get(), out[1].get(), 2}; // errors: the debug log
    pid_t pid = 0;
    const int error = process::spawnChild(kTool, argv, environ, fds, 3, &pid);
    in[0].reset();
    out[1].reset();
    if (error) {
        errno = error;
        return false;
    }
    const uint64_t end = now() + kToolMs;
    size_t used = 0;
    bool ended = false, fits = true;
    while (!ended && now() < end) {
        struct pollfd ready = {out[0].get(), POLLIN, 0};
        if (poll(&ready, 1, 100) <= 0) {
            continue;
        }
        char spare[512];
        const bool room = output && used + 1 < size;
        const ssize_t n = read(out[0].get(), room ? output + used : spare,
                               room ? size - 1 - used : sizeof(spare));
        ended = !n || (n < 0 && errno != EINTR);
        used += room && n > 0 ? static_cast<size_t>(n) : 0;
        fits = fits && (room || n <= 0 || !output);
    }
    if (output) {
        output[used] = 0;
    }
    int status = 0;
    if (!ended) {
        (void)kill(pid, SIGKILL);
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (!ended || !fits || !WIFEXITED(status) || WEXITSTATUS(status)) {
        errno = EIO;
        return false;
    }
    return true;
}

/* The rules as they are, malloc'ed; NULL: errno. */
char *listRules() {
    char tool[] = "xtables-multi", what[] = "iptables", wait[] = "-w", list[] = "-S";
    char *const argv[] = {tool, what, wait, list, NULL};
    char *listing = static_cast<char *>(malloc(kListingMax));
    if (listing && !runTool(argv, "", listing, kListingMax)) {
        const int saved = errno;
        free(listing);
        errno = saved;
        return NULL;
    }
    return listing;
}

bool apply(const char *change) {
    char tool[] = "xtables-multi", what[] = "iptables-restore", keep[] = "--noflush";
    char *const argv[] = {tool, what, keep, NULL};
    return runTool(argv, change, NULL, 0);
}

enum Change { kReplace, kAdd, kRemove };

/* The kernel refuses a table another program changed since it was read: read again. */
int change(Change what, const char *label, bool prefix, const iptables::Rule *rule) {
    char text[kChangeMax];
    unsigned removed = 0;
    for (int attempt = 0; attempt < 3; ++attempt) {
        char *listing = listRules();
        if (!listing) {
            return -1;
        }
        const int length =
            what == kReplace ? iptables::replaceRule(listing, label, *rule, text, sizeof(text))
            : what == kAdd
                ? iptables::addRule(listing, label, *rule, text, sizeof(text))
                : iptables::removeRules(listing, label, prefix, text, sizeof(text), &removed);
        free(listing);
        if (length < 0) {
            errno = ENOBUFS;
            return -1;
        }
        if (!length || apply(text)) {
            return static_cast<int>(removed);
        }
    }
    errno = EBUSY;
    return -1;
}

bool interfaceValid(const char *name) {
    return name && *name && strlen(name) < 16;
}

bool labelValid(const char *label) {
    return label && (!strncmp(label, "nbt-manager", 11) || !strncmp(label, "nbt-door", 8));
}

int appLabel(const char *app, char (&out)[80]) {
    const int n = snprintf(out, sizeof(out), "nbt-app-%s", app ? app : "");
    if (n < 0 || static_cast<size_t>(n) >= sizeof(out) || (app && !*app)) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

} // namespace
} // namespace worker
} // namespace nbt

using namespace nbt::worker;

int nbt_firewall_open_label(const char *interface_name, uint32_t address, uint16_t port,
                            const char *label) {
    if (!labelValid(label) || !interfaceValid(interface_name) || !address || !port) {
        errno = EINVAL;
        return -1;
    }
    const iptables::Rule rule = {interface_name, address, port};
    return change(kReplace, label, false, &rule) < 0 ? -1 : 0;
}

int nbt_firewall_close_label(const char *label) {
    if (!labelValid(label)) {
        errno = EINVAL;
        return -1;
    }
    return change(kRemove, label, true, NULL); // and "<label>-<interface>"
}

int nbt_firewall_app_add(const char *app, const char *interface_name, uint16_t port) {
    char label[80];
    if (!app || !interfaceValid(interface_name) || !port) {
        errno = EINVAL;
        return -1;
    }
    const iptables::Rule rule = {interface_name, 0, port};
    return appLabel(app, label) || change(kAdd, label, false, &rule) < 0 ? -1 : 0;
}

int nbt_firewall_app_close(const char *app) {
    char label[80], chain[iptables::kChainMax + 1];
    if (appLabel(app, label)) {
        return -1;
    }
    iptables::chainOf(label, chain);
    return change(kRemove, chain, !app, NULL);
}

int nbt_firewall_app_find(const char *app, const char *interface_name, uint16_t port,
                          unsigned *index, unsigned *count, int *running) {
    char label[80];
    if (!app || !interfaceValid(interface_name) || !port || !index || !count || !running ||
        appLabel(app, label)) {
        errno = EINVAL;
        return -1;
    }
    *index = *count = 0;
    *running = -1;
    char *listing = listRules();
    if (!listing) {
        return -1;
    }
    *running = 1;
    const iptables::Rule rule = {interface_name, 0, port};
    const int found = iptables::findRule(listing, label, rule, index, count);
    free(listing);
    return found;
}

#endif
