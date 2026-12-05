// SPDX-License-Identifier: MPL-2.0
// The CarPlay hotspot's saved network and the live Wi-Fi Direct record
// (capability `wifi`, docs/wifi-bridge.md).
#include "nbt/core/secure.hpp"
#include "nbt/worker/wifi_direct.hpp"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <memory>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace worker {
namespace {

const size_t kFileMax = 16384;

int hexValue(unsigned char c) {
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}

} // namespace

bool hotspotFromCarplayConfig(const char *text, size_t size, char ssid[kWifiSsidMax + 1],
                              char pass[kWifiPassMax + 1]) {
    bool section = false;
    ssid[0] = pass[0] = 0;
    for (size_t pos = 0; pos < size;) {
        const char *line = text + pos;
        const char *end = static_cast<const char *>(memchr(line, '\n', size - pos));
        size_t length = end ? static_cast<size_t>(end - line) : size - pos;
        pos += length + 1;
        while (length && isspace(static_cast<unsigned char>(line[length - 1]))) {
            --length;
        }
        while (length && isspace(static_cast<unsigned char>(*line))) {
            ++line;
            --length;
        }
        if (length && line[0] == '[') {
            section = length == 6 && !strncasecmp(line, "[wifi]", 6);
            continue;
        }
        const char *equals = static_cast<const char *>(memchr(line, '=', length));
        if (!section || !equals || line[0] == '#' || line[0] == ';') {
            continue;
        }
        size_t key = static_cast<size_t>(equals - line);
        while (key && isspace(static_cast<unsigned char>(line[key - 1]))) {
            --key;
        }
        const char *value = equals + 1;
        size_t valueLength = length - static_cast<size_t>(value - line);
        while (valueLength && isspace(static_cast<unsigned char>(*value))) {
            ++value;
            --valueLength;
        }
        if (key == 4 && !strncasecmp(line, "ssid", 4) && valueLength &&
            valueLength <= kWifiSsidMax) {
            memcpy(ssid, value, valueLength);
            ssid[valueLength] = 0;
        } else if (key == 10 && !strncasecmp(line, "passphrase", 10) && valueLength >= 8 &&
                   valueLength <= kWifiPassMax) {
            memcpy(pass, value, valueLength);
            pass[valueLength] = 0;
        }
    }
    const bool ok = ssid[0] && pass[0];
    if (!ok) {
        core::secureClear(pass, kWifiPassMax + 1);
    }
    return ok;
}

unsigned savedHotspot(char ssid[kWifiSsidMax + 1], char pass[2][kWifiPassMax + 1]) {
    // iap2.cfg first: Connectivity keeps it in step with the running hotspot;
    // iap2_Wifi.cfg can hold an older passphrase (NBT-AAD's notes).
    static const char *const kHotspotPaths[] = {
        "/var/opt/conn/carplay/iap2.cfg", "/fs/sda1/opt/conn/carplay/iap2.cfg",
        "/var/opt/conn/carplay/iap2_Wifi.cfg", "/fs/sda1/opt/conn/carplay/iap2_Wifi.cfg"};
    std::unique_ptr<char[]> buffer(new (std::nothrow) char[kFileMax]);
    unsigned count = 0;
    ssid[0] = 0;
    for (size_t i = 0; buffer && count < 2 && i < sizeof(kHotspotPaths) / sizeof(kHotspotPaths[0]);
         ++i) {
        char name[kWifiSsidMax + 1], secret[kWifiPassMax + 1];
        size_t length = 0;
        if (readCarFile(kHotspotPaths[i], buffer.get(), kFileMax, &length) &&
            hotspotFromCarplayConfig(buffer.get(), length, name, secret)) {
            if (!ssid[0]) {
                memcpy(ssid, name, sizeof(name));
            }
            if (!count || strcmp(pass[0], secret)) {
                memcpy(pass[count++], secret, sizeof(secret));
            }
        }
        core::secureClear(secret, sizeof(secret));
    }
    if (buffer) {
        core::secureClear(buffer.get(), kFileMax);
    }
    return count;
}

namespace {

const char *wfdLivePath() {
#ifdef NBT_TESTING
    if (getenv("NBT_TEST_WFD_LIVE")) {
        return getenv("NBT_TEST_WFD_LIVE");
    }
#endif
    return "/dev/shmem/nbt-wfd-live";
}

void putHex(char *out, const char *text) {
    static const char kDigits[] = "0123456789abcdef";
    for (; *text; ++text) {
        *out++ = kDigits[static_cast<unsigned char>(*text) >> 4];
        *out++ = kDigits[static_cast<unsigned char>(*text) & 15];
    }
    *out = 0;
}

bool takeHex(const char *text, size_t length, char *out, size_t max) {
    if (length % 2 || length / 2 > max) {
        return false;
    }
    for (size_t i = 0; i < length; i += 2) {
        const int high = hexValue(static_cast<unsigned char>(text[i]));
        const int low = hexValue(static_cast<unsigned char>(text[i + 1]));
        if (high < 0 || low < 0 || (high << 4 | low) < 0x20) {
            return false;
        }
        out[i / 2] = static_cast<char>(high << 4 | low);
    }
    out[length / 2] = 0;
    return true;
}

} // namespace

bool writeWfdLive(const char *ssid, const char *pass) {
    char text[16 + 2 * (kWifiSsidMax + kWifiPassMax)], hexSsid[2 * kWifiSsidMax + 1],
        hexPass[2 * kWifiPassMax + 1];
    if (!ssid || !pass || strlen(ssid) > kWifiSsidMax || strlen(pass) > kWifiPassMax) {
        return false;
    }
    putHex(hexSsid, ssid);
    putHex(hexPass, pass);
    const int n = snprintf(text, sizeof(text), "ssid=%s\npass=%s\n", hexSsid, hexPass);
    core::secureClear(hexPass, sizeof(hexPass));
    bool ok = n > 0 && static_cast<size_t>(n) < sizeof(text);
    // Rewritten in place: the car's /dev/shmem takes no rename (EXDEV on
    // QNX 6.5, so applications never got the group). Our own file only.
    struct stat named, st;
    if (ok && !lstat(wfdLivePath(), &named) &&
        (!S_ISREG(named.st_mode) || named.st_uid != geteuid())) {
        errno = EPERM;
        ok = false;
    }
    int flags = O_WRONLY | O_CREAT;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = ok ? open(wfdLivePath(), flags, 0600) : -1;
    ok = fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
         !fchmod(fd, 0600) && !ftruncate(fd, 0) && write(fd, text, static_cast<size_t>(n)) == n;
    if (fd >= 0) {
        ok = !close(fd) && ok;
    }
    core::secureClear(text, sizeof(text));
    return ok;
}

bool readWfdLive(char ssid[kWifiSsidMax + 1], char pass[kWifiPassMax + 1]) {
    char text[16 + 2 * (kWifiSsidMax + kWifiPassMax)];
    const int fd = open(wfdLivePath(), O_RDONLY);
    if (fd < 0) {
        return false;
    }
    const ssize_t got = read(fd, text, sizeof(text) - 1);
    close(fd);
    bool ok = false;
    if (got > 0) {
        text[got] = 0;
        const char *passLine = strstr(text, "\npass=");
        const char *passEnd = passLine ? strchr(passLine + 6, '\n') : NULL;
        ok = !strncmp(text, "ssid=", 5) && passLine && passEnd && !passEnd[1] &&
             takeHex(text + 5, static_cast<size_t>(passLine - text - 5), ssid, kWifiSsidMax) &&
             takeHex(passLine + 6, static_cast<size_t>(passEnd - passLine - 6), pass,
                     kWifiPassMax) &&
             ssid[0] && strlen(pass) >= 8;
    }
    core::secureClear(text, sizeof(text));
    if (!ok) {
        core::secureClear(pass, kWifiPassMax + 1);
    }
    return ok;
}

} // namespace worker
} // namespace nbt
