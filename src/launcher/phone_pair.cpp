// SPDX-License-Identifier: MPL-2.0
/* Pair a phone for the installer (phone_pair.hpp): the GUI's pairing commands on the
 * worker's channel, what the car's screen would show as lines on standard output, the
 * owner's answer from the answer record. */
#include "nbt/launcher/phone_pair.hpp"

#include "nbt/core/secure.hpp"
#include "nbt/core/system.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/gui/wifi_code.hpp"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace launcher {
namespace {

const unsigned kPollMs = 250;
const unsigned kRequestMs = 5000;
/* Reopened while no phone asked: a Wi-Fi proposal ends with its window (60 s), so a phone
 * asking late still leaves 40 s to answer; USB's window lasts 300 s, its proposal 60 s. */
const uint64_t kReopenWifiMs = 20000;
const uint64_t kReopenUsbMs = 240000;
const uint64_t kTickMs = 10000; // WAITING <seconds left>: also finds a closed SSH session
const size_t kIdMax = 32;       // an action id: 32 hex digits

uint64_t now() {
    const core::Result<uint64_t> ms = core::monotonicMs();
    return ms.ok() ? ms.value() : 0;
}

bool ask(gui::WorkerClient &worker, const char *command, char *reply, size_t size) {
    return worker.request(command, core::Span<char>(reply, size), kRequestMs).ok();
}

/* `line` cut at its tabs, at most `max` fields. */
size_t split(char *line, char **out, size_t max) {
    size_t n = 0;
    for (char *p = line; p && n < max; ++n) {
        out[n] = p;
        p = strchr(p, '\t');
        if (p) {
            *p++ = 0;
        }
    }
    return n;
}

int result(FILE *out, int code, const char *word, const char *why = NULL) {
    if (why) {
        fprintf(out, "RESULT %s %s\n", word, why);
    } else {
        fprintf(out, "RESULT %s\n", word);
    }
    fflush(out);
    return code;
}

/* A worker's refusal ("ERR <reason>") as the RESULT line. */
int refused(FILE *out, const char *reply) {
    const char *why = !strncmp(reply, "ERR ", 4) ? reply + 4 : reply;
    if (!strncmp(why, "connection-", 11) || !strcmp(why, "network-unavailable")) {
        return result(out, kPairUnavailable, "UNAVAILABLE", why);
    }
    return result(out, kPairBusy, "BUSY", why); // usb-busy, phones (an install under way)
}

/* The answer record answers `id`: true, with `yes`. */
bool answered(const char *id, bool *yes) {
    const int fd = gui::privateRecordOpen(pairAnswerPath(), false);
    if (fd < 0) {
        return false;
    }
    char text[64] = {0};
    const ssize_t n = read(fd, text, sizeof(text) - 1);
    close(fd);
    const size_t length = strlen(id);
    if (n <= 0 || static_cast<size_t>(n) <= length || memcmp(text, id, length) ||
        text[length] != ' ') {
        return false;
    }
    const char *word = text + length + 1;
    *yes = !strcmp(word, "yes\n");
    return *yes || !strcmp(word, "no\n");
}

/* SESSION on the car's Wi-Fi: its address and Wi-Fi code; 0, else the RESULT's status. */
int wifiSession(gui::WorkerClient &worker, const PairOptions &o, FILE *out) {
    char command[64], reply[512];
    snprintf(command, sizeof(command), "SESSION %s %u", o.iface, o.port);
    if (!ask(worker, command, reply, sizeof(reply))) {
        return result(out, kPairNotPaired, "FAILED", "the manager did not answer");
    }
    if (!strncmp(reply, "ERR ", 4)) {
        return refused(out, reply);
    }
    char *f[4];
    const size_t n = split(reply, f, 4);
    if (n < 2 || strcmp(f[0], "SESSION")) {
        core::secureClear(reply, sizeof(reply));
        return result(out, kPairNotPaired, "FAILED", "unexpected session reply");
    }
    fprintf(out, "LISTENING %s\n", f[1]);
    char code[256];
    if (n == 4 && gui::wifiCodeText(f[2], f[3], core::Span<char>(code, sizeof(code))).ok()) {
        fprintf(out, "QR %s\n", code); // the passphrase: the installer shows it, never logs it
    } else {
        fprintf(out, "QR none\n");
    }
    fflush(out);
    core::secureClear(code, sizeof(code));
    core::secureClear(reply, sizeof(reply));
    return 0;
}

int session(gui::WorkerClient &worker, const PairOptions &o, volatile const int *stop, FILE *out) {
    if (!o.usb) {
        const int failed = wifiSession(worker, o, out);
        if (failed) {
            return failed;
        }
    }
    const char *open = o.usb ? "PHONE OPEN USB" : "PHONE OPEN";
    char reply[1024];
    if (!ask(worker, open, reply, sizeof(reply))) {
        return result(out, kPairNotPaired, "FAILED", "the manager did not answer");
    }
    if (strcmp(reply, "OK")) {
        return refused(out, reply);
    }
    char proposal[kIdMax + 1] = {0}, name[40] = {0}, state[16] = {0};
    const uint64_t reopen = o.usb ? kReopenUsbMs : kReopenWifiMs;
    const uint64_t deadline = now() + o.timeoutS * 1000ull;
    uint64_t reopenAt = now() + reopen, tickAt = 0;
    for (uint64_t t = now(); t && t < deadline && !*stop && !ferror(out); t = now()) {
        if (t >= tickAt) {
            fprintf(out, "WAITING %u\n", static_cast<unsigned>((deadline - t + 999) / 1000));
            fflush(out);
            tickAt = t + kTickMs;
        }
        if (!proposal[0] && t >= reopenAt) { // ERR phones: a phone asked meanwhile
            if (!ask(worker, open, reply, sizeof(reply))) {
                return result(out, kPairNotPaired, "FAILED", "the manager did not answer");
            }
            reopenAt = t + reopen;
        }
        if (!ask(worker, "PHONE STATUS", reply, sizeof(reply))) {
            return result(out, kPairNotPaired, "FAILED", "the manager did not answer");
        }
        char *f[6];
        const size_t n = split(reply, f, 6);
        if (n >= 5 && !strcmp(f[1], "pair") && strlen(f[2]) <= kIdMax && strcmp(f[2], proposal)) {
            snprintf(proposal, sizeof(proposal), "%s", f[2]);
            snprintf(name, sizeof(name), "%s", f[3]);
            fprintf(out, "PROPOSAL %s %s %s\n", proposal, f[4], name);
            fflush(out);
        } else if (n >= 2 && strcmp(f[1], "pair") && proposal[0]) {
            fprintf(out, "EXPIRED %s\n", proposal); // gone unanswered (60 s), or unplugged
            fflush(out);
            proposal[0] = 0;
            reopenAt = 0;
        } else if (n >= 2 && !strcmp(f[1], "usb-wait") != !strcmp(state, "usb-wait")) {
            fprintf(out, !strcmp(f[1], "usb-wait") ? "USB connect\n" : "USB ready\n");
            fflush(out);
        }
        if (n >= 2 && strlen(f[1]) < sizeof(state)) {
            memcpy(state, f[1], strlen(f[1]) + 1);
        }
        bool yes = false;
        if (proposal[0] && answered(proposal, &yes)) {
            char command[64];
            snprintf(command, sizeof(command), "PHONE %s %s", yes ? "YES" : "NO", proposal);
            const bool done = ask(worker, command, reply, sizeof(reply));
            if (done && !strcmp(reply, "OK paired")) {
                return result(out, kPairPaired, "PAIRED", name);
            }
            if (done && !strncmp(reply, "OK ", 3)) {
                return result(out, kPairNotPaired, "REFUSED", reply + 3);
            }
            return result(out, kPairNotPaired, "FAILED", done ? reply : "no answer");
        }
        usleep(kPollMs * 1000);
    }
    return *stop ? result(out, kPairNotPaired, "STOPPED") : result(out, kPairNotPaired, "TIMEOUT");
}

} // namespace

const char *pairAnswerPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_PAIR_ANSWER");
    if (path && *path) {
        return path;
    }
#endif
    return "/dev/shmem/nbt-manager.pair-answer";
}

int pairPhoneSession(gui::WorkerClient &worker, const PairOptions &options,
                     volatile const int *stop, FILE *out) {
    (void)unlink(pairAnswerPath()); // an earlier session's answer
    const int code = session(worker, options, stop, out);
    char reply[64];
    (void)ask(worker, "PHONE CLOSE", reply, sizeof(reply)); // a window or proposal left open
    (void)unlink(pairAnswerPath());
    return code;
}

} // namespace launcher
} // namespace nbt
