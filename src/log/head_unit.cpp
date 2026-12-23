// SPDX-License-Identifier: MPL-2.0
#include "nbt/log/head_unit.hpp"

#include "nbt/log.h"
#include "nbt/platform/unit.hpp"

#include <errno.h>
#include <fcntl.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace log {
namespace {

const char kWifiDirect[] = "/opt/conn/bin/wifidir_app";
const char kCarplayIni[] = "/opt/conn/data/carplay/carplay.ini";
// The largest file hashed (wpa_supplicant is about 450 KB): anything bigger
// is not the program meant and is shown as missing.
const off_t kHashMax = 8 * 1024 * 1024;

// A build of the unit whose builds start with `prefix`.
bool buildOf(const char *version, const char *prefix) {
    const size_t length = strlen(prefix);
    if (!length) { // EntryNav2's /etc/version: a date and time, digits alone
        return version[0] && !version[strspn(version, "0123456789")];
    }
    return !strncmp(version, prefix, length) && version[length];
}

// `path` on the car; host tests put the car's files under NBT_TEST_CAR_ROOT.
bool carPath(const char *path, char *where, size_t size) {
    const char *root = "";
#ifdef NBT_TESTING
    root = getenv("NBT_TEST_CAR_ROOT") ? getenv("NBT_TEST_CAR_ROOT") : "/nonexistent";
#endif
    const int n = snprintf(where, size, "%s%s", root, path);
    return n > 0 && static_cast<size_t>(n) < size;
}

int openCarFile(const char *path) {
    char where[256];
    if (!carPath(path, where, sizeof(where))) {
        return -1;
    }
    const int fd = open(where, O_RDONLY);
    struct stat st;
    if (fd >= 0 && (fstat(fd, &st) || !S_ISREG(st.st_mode))) {
        close(fd);
        return -1;
    }
    return fd;
}

bool exists(const char *path) {
    const int fd = openCarFile(path);
    if (fd < 0) {
        return false;
    }
    close(fd);
    return true;
}

// The first 12 hex digits of the file's SHA-1, "-" when it cannot be read.
void shortSha1(const char *path, char (&out)[13]) {
    strcpy(out, "-");
    const int fd = openCarFile(path);
    if (fd < 0) {
        return;
    }
    SHA_CTX context;
    unsigned char buffer[4096];
    off_t total = 0;
    bool good = SHA1_Init(&context) == 1;
    for (;;) {
        const ssize_t n = read(fd, buffer, sizeof(buffer));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 || (total += n) > kHashMax) {
            good = false;
        }
        if (n <= 0 || !good) {
            break;
        }
        good = SHA1_Update(&context, buffer, static_cast<size_t>(n)) == 1;
    }
    close(fd);
    unsigned char digest[SHA_DIGEST_LENGTH];
    if (!good || SHA1_Final(digest, &context) != 1) {
        return;
    }
    for (int i = 0; i < 6; ++i) {
        snprintf(out + 2 * i, 3, "%02x", digest[i]);
    }
}

} // namespace

bool firmwareVersion(char (&out)[kFirmwareMax + 1]) {
    out[0] = 0;
    const int fd = openCarFile(platform::unit().firmwareFile);
    if (fd < 0) {
        return false;
    }
    char text[kFirmwareMax + 3]; // the version, then CR LF (the car's file) or LF
    ssize_t used = 0;
    while (used < static_cast<ssize_t>(sizeof(text))) {
        const ssize_t n = read(fd, text + used, sizeof(text) - static_cast<size_t>(used));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        used += n;
    }
    close(fd);
    size_t length = 0;
    while (length < static_cast<size_t>(used) && length <= kFirmwareMax) {
        const char c = text[length];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '.' || c == '-')) {
            break;
        }
        ++length;
    }
    const char *rest = text + length;
    const size_t left = static_cast<size_t>(used) - length;
    const bool ended = !left || (left >= 1 && rest[0] == '\n') ||
                       (left >= 2 && rest[0] == '\r' && rest[1] == '\n');
    if (!length || length > kFirmwareMax || !ended) {
        return false;
    }
    memcpy(out, text, length);
    out[length] = 0;
    return true;
}

Platform firmwarePlatform(const char *version) {
    if (buildOf(version, platform::kEvo.firmwarePrefix)) {
        return Platform::Evo;
    }
    if (buildOf(version, platform::kOriginalNbt.firmwarePrefix)) {
        return Platform::OriginalNbt;
    }
    return Platform::Unknown;
}

bool firmwareOfThisUnit(const char *version) {
    return buildOf(version, platform::unit().firmwarePrefix);
}

WifiParts wifiParts() {
    WifiParts parts;
    parts.wifiDirect = exists(kWifiDirect);
    parts.carplay = exists(kCarplayIni);
    return parts;
}

void wifiFingerprint(char *out, size_t size) {
    // libwfdcfg's folder (the package's, or the path iDrive loads from): the
    // first one found.
    static const char *const kWfdcfg[] = {
        "/lib/graphics/omap5430/libwfdcfg.so", // the HMI's library path (car inventory)
        "/lib/graphics/omap5430_ES2_0/libwfdcfg.so",
        "/fs/sda0/repository/istep/lib/graphics/omap5430_ES2_0/libwfdcfg.so"};
    char direct[13], supplicant[13], wfdcfg[13], mdns[13];
    shortSha1(kWifiDirect, direct);
    shortSha1("/opt/conn/bin/wpa_supplicant", supplicant);
    shortSha1("/opt/conn/bin/carplay/mdnsd", mdns);
    strcpy(wfdcfg, "-");
    for (size_t i = 0; i < sizeof(kWfdcfg) / sizeof(kWfdcfg[0]) && wfdcfg[0] == '-'; ++i) {
        shortSha1(kWfdcfg[i], wfdcfg);
    }
    snprintf(out, size, "wifidir_app %s, wpa_supplicant %s, libwfdcfg %s, mdnsd %s", direct,
             supplicant, wfdcfg, mdns);
}

void logHeadUnit() {
    char version[kFirmwareMax + 1];
    if (!firmwareVersion(version)) {
        nbt_logf("head unit: build unknown (%s unreadable)", platform::unit().firmwareFile);
    } else {
        const Platform platform = firmwarePlatform(version);
        nbt_logf("head unit: %s%s", version,
                 firmwareOfThisUnit(version)         ? ""
                 : platform == Platform::OriginalNbt ? " (NBT, not this build's unit)"
                 : platform == Platform::Evo         ? " (NBT EVO, not this build's unit)"
                                                     : " (not an NBT build string)");
    }
    const WifiParts parts = wifiParts();
    char fingerprint[128];
    wifiFingerprint(fingerprint, sizeof(fingerprint));
    nbt_logf("head unit Wi-Fi: Wi-Fi Direct %s, CarPlay %s; %s", parts.wifiDirect ? "yes" : "no",
             parts.carplay ? "yes" : "no", fingerprint);
}

} // namespace log
} // namespace nbt
