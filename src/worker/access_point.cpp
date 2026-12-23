// SPDX-License-Identifier: MPL-2.0
/* iDrive's WLAN access point for Pair a phone, read, never changed: on the NBT with the unit's
 * Marvell uAP tool (two reads, a second each at most), on the EntryNav2 from hostapd's file. */
#include "nbt/worker/access_point.hpp"

#include "nbt/core/secure.hpp"
#include "nbt/core/system.hpp"
#include "nbt/log.h"
#include "nbt/platform/unit.hpp"
#include "nbt/process/child_spawn.hpp"
#include "nbt/worker/phone_network.hpp"
#include "nbt/worker/wifi_direct_most.hpp"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
#ifndef O_NOFOLLOW // QNX 6.5, which reads no such file
#define O_NOFOLLOW 0
#endif

namespace nbt {
namespace worker {
namespace {

const uint64_t kToolMs = 1000;
const size_t kOutputMax = 1024; // uaputl prints a line or two
const size_t kConfigMax = 8192;

uint64_t now() {
    const core::Result<uint64_t> ms = core::monotonicMs();
    return ms.ok() ? ms.value() : 0;
}

const char *tool() {
#ifdef NBT_TESTING
    const char *test = getenv("NBT_TEST_AP_TOOL");
    if (test && *test) {
        return test;
    }
#endif
    return platform::unit().apTool;
}

const char *config() {
#ifdef NBT_TESTING
    const char *test = getenv("NBT_TEST_AP_CONFIG");
    if (test && *test) {
        return test;
    }
#endif
    return platform::unit().apConfig;
}

/* hostapd's configuration: a file of the account the manager runs as (root), whole. */
bool readConfig(char *out, size_t capacity, size_t *length) {
    const int fd = open(config(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    struct stat info;
    ssize_t n = -1;
    if (fd >= 0 && !fstat(fd, &info) && S_ISREG(info.st_mode) && info.st_uid == geteuid()) {
        do {
            n = read(fd, out, capacity);
        } while (n < 0 && errno == EINTR);
    }
    if (fd >= 0) {
        close(fd);
    }
    *length = n > 0 ? static_cast<size_t>(n) : 0;
    return n > 0 && *length < capacity;
}

bool configCredentials(char ssid[kWifiSsidMax + 1], char pass[kWifiPassMax + 1]) {
    char text[kConfigMax];
    size_t length = 0;
    const bool ok = readConfig(text, sizeof(text), &length) &&
                    accessPointSetting(text, length, "ssid", ssid, kWifiSsidMax + 1) &&
                    validWfdSsid(ssid) &&
                    accessPointSetting(text, length, "wpa_passphrase", pass, kWifiPassMax + 1) &&
                    validWfdPassphrase(pass, strlen(pass));
    core::secureClear(text, sizeof(text));
    return ok;
}

/* `tool command`'s standard output, at most `capacity` - 1 bytes, read by `endMs`; false
 * when it did not run, failed or took longer. */
bool run(const char *command, char *out, size_t capacity, uint64_t endMs) {
    int pipeFds[2];
    if (pipe(pipeFds)) {
        return false;
    }
    (void)fcntl(pipeFds[0], F_SETFD, FD_CLOEXEC);
    char *argv[] = {const_cast<char *>(tool()), const_cast<char *>(command), NULL};
    const int fds[3] = {-1, pipeFds[1], -1};
    pid_t pid = 0;
    const int spawned = process::spawnChild(argv[0], argv, environ, fds, 3, &pid);
    close(pipeFds[1]);
    size_t used = 0;
    bool ended = false; // its end of the pipe closed
    while (!spawned && !ended && used + 1 < capacity) {
        const uint64_t at = now();
        if (!at || at >= endMs) {
            break;
        }
        fd_set readers;
        FD_ZERO(&readers);
        FD_SET(pipeFds[0], &readers);
        const uint64_t left = endMs - at;
        struct timeval wait = {static_cast<time_t>(left / 1000),
                               static_cast<long>((left % 1000) * 1000)};
        const int ready = select(pipeFds[0] + 1, &readers, NULL, NULL, &wait);
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        const ssize_t n = ready > 0 ? read(pipeFds[0], out + used, capacity - 1 - used) : -1;
        if (n < 0 && ready > 0 && errno == EINTR) {
            continue;
        }
        ended = n == 0;
        if (n <= 0) {
            break;
        }
        used += static_cast<size_t>(n);
    }
    close(pipeFds[0]);
    out[used] = 0;
    if (spawned) {
        return false;
    }
    int status = 0;
    pid_t done = 0;
    while ((done = waitpid(pid, &status, WNOHANG)) == 0 && ended && now() < endMs) {
        usleep(10000);
    }
    if (done == 0) { // still running: stopped, and its output not trusted
        (void)kill(pid, SIGKILL);
        (void)waitpid(pid, &status, 0);
        return false;
    }
    return done == pid && ended && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool readCredentials(uint64_t deadlineMs, ReadyWifiCredentials *out) {
    char pass[kWifiPassMax + 1];
    const bool ok =
        accessPointCredentials(deadlineMs, out->ssid, pass) && out->pass.set(pass, strlen(pass));
    core::secureClear(pass, sizeof(pass));
    if (!ok) {
        out->clear();
        return false;
    }
    out->managed = true;
    out->source = "the access point";
    return true;
}

} // namespace

bool accessPointCredentials(uint64_t deadlineMs, char ssid[kWifiSsidMax + 1],
                            char pass[kWifiPassMax + 1]) {
    if (!ssid || !pass) {
        return false;
    }
    ssid[0] = 0;
    pass[0] = 0;
    char text[kOutputMax];
    char rawPass[kWifiPassMax + 2] = {0};
    uint64_t endMs = now() + kToolMs;
    bool ok = tool() &&
              run("sys_cfg_ssid", text, sizeof(text), endMs < deadlineMs ? endMs : deadlineMs) &&
              accessPointField(text, strlen(text), "SSID", ssid, kWifiSsidMax + 1) &&
              validWfdSsid(ssid);
    endMs = now() + kToolMs;
    ok = ok &&
         run("sys_cfg_wpa_passphrase", text, sizeof(text),
             endMs < deadlineMs ? endMs : deadlineMs) &&
         accessPointField(text, strlen(text), "WPA passphrase", rawPass, sizeof(rawPass)) &&
         validWfdPassphrase(rawPass, strlen(rawPass));
    if (ok) {
        memcpy(pass, rawPass, strlen(rawPass) + 1);
    }
    ok = ok || (!tool() && config() && configCredentials(ssid, pass));
    core::secureClear(text, sizeof(text));
    core::secureClear(rawPass, sizeof(rawPass));
    if (!ok) {
        core::secureClear(ssid, kWifiSsidMax + 1);
        core::secureClear(pass, kWifiPassMax + 1);
        return false;
    }
    return true;
}

bool accessPointDetails(uint64_t deadlineMs, AccessPointDetails *out) {
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (!tool()) {
        return false;
    }
    struct Read {
        const char *command, *label;
        char *value;
        size_t capacity;
    };
    char channel[8] = {0};
    const Read reads[] = {{"sys_cfg_channel", "Channel", channel, sizeof(channel)},
                          {"sys_cfg_channel", "Mode", out->mode, sizeof(out->mode)},
                          {"sys_cfg_bss_status", "BSS status", out->bss, sizeof(out->bss)},
                          {"sys_cfg_protocol", "PROTOCOL", out->protocol, sizeof(out->protocol)},
                          {"sys_cfg_cipher", "PairwiseCipher", out->cipher, sizeof(out->cipher)}};
    char text[kOutputMax];
    const char *ran = NULL;
    bool ok = false, any = false;
    for (size_t i = 0; i < sizeof(reads) / sizeof(reads[0]); ++i) {
        if (reads[i].command != ran) { // the same command's lines are read once
            const uint64_t endMs = now() + kToolMs;
            ran = reads[i].command;
            ok = run(ran, text, sizeof(text), endMs < deadlineMs ? endMs : deadlineMs);
        }
        any = (ok && accessPointField(text, strlen(text), reads[i].label, reads[i].value,
                                      reads[i].capacity)) ||
              any;
    }
    core::secureClear(text, sizeof(text));
    unsigned number = 0;
    char extra = 0;
    if (channel[0] && sscanf(channel, "%u%c", &number, &extra) == 1 && number < 200) {
        out->channel = number;
    }
    return any;
}

const char *accessPointInterface() {
#ifdef NBT_TESTING
    const char *test = getenv("NBT_TEST_AP_IFACE");
    if (test && *test) {
        return test;
    }
#endif
    const platform::Unit &unit = platform::unit();
    return unit.apTool || unit.apConfig ? unit.phoneWifi : NULL;
}

bool accessPointField(const char *text, size_t size, const char *label, char *out,
                      size_t capacity) {
    const size_t labelLength = strlen(label);
    for (size_t line = 0; line < size;) {
        size_t end = line;
        while (end < size && text[end] != '\n') {
            ++end;
        }
        size_t stop = end;
        while (stop > line && (text[stop - 1] == '\r' || text[stop - 1] == ' ')) {
            --stop;
        }
        // "<label> = <value>", spaces before '=' as uaputl aligns some ("Mode    = ").
        size_t at = line + labelLength, spaces = 0;
        if (stop - line > labelLength && !memcmp(text + line, label, labelLength)) {
            while (at < stop && text[at] == ' ') {
                ++at;
                ++spaces;
            }
        }
        const size_t length =
            spaces && stop - at > 2 && text[at] == '=' && text[at + 1] == ' ' ? stop - at - 2 : 0;
        if (length && length < capacity) {
            memcpy(out, text + at + 2, length);
            out[length] = 0;
            return true;
        }
        line = end + 1;
    }
    return false;
}

bool accessPointSetting(const char *text, size_t size, const char *name, char *out,
                        size_t capacity) {
    const size_t nameLength = strlen(name);
    bool found = false;
    for (size_t line = 0; line < size;) {
        const char *newline = static_cast<const char *>(memchr(text + line, '\n', size - line));
        const size_t end = newline ? static_cast<size_t>(newline - text) : size;
        if (end - line > nameLength && !memcmp(text + line, name, nameLength) &&
            text[line + nameLength] == '=') {
            const size_t length = end - line - nameLength - 1;
            found = length < capacity;
            if (found) {
                memcpy(out, text + line + nameLength + 1, length);
                out[length] = 0;
            }
        }
        line = end + 1;
    }
    return found;
}

bool accessPointSession(const char *iface, uint64_t deadlineMs, ReadyWifiCredentials *out) {
    static bool downLogged = false, unreadLogged = false; // once per process each
    out->clear();
    if (!interfaceReady(iface, NULL)) {
        if (!downLogged) {
            downLogged = true;
            nbt_logf("car Wi-Fi: %s is not up (iDrive's WLAN is off)", iface);
        }
        return false;
    }
    if (!readCredentials(deadlineMs, out)) {
        if (!unreadLogged) {
            unreadLogged = true;
            nbt_logf("car Wi-Fi: %s is up; its name and key were not readable (%s)", iface,
                     tool()     ? tool()
                     : config() ? config()
                                : "no tool");
        }
        return true;
    }
    nbt_logf("car Wi-Fi ready on %s (name and key from %s)", iface, out->source);
    return true;
}

} // namespace worker
} // namespace nbt
