// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/phone_link.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/util.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace worker {
const char *phoneLink(bool usbReady, uint64_t wifiHeardMs, uint64_t now) {
    if (usbReady) {
        return "usb";
    }
    return wifiHeardMs && now >= wifiHeardMs && now - wifiHeardMs < kPhoneWifiLinkMs ? "wifi"
                                                                                     : "none";
}
bool phoneLinkAppend(char *reply, size_t size, const char *link) {
    const size_t length = strlen(reply);
    if (!length || reply[length - 1] != '\n') {
        return false;
    }
    const int n = snprintf(reply + length - 1, size - length + 1, "\tlink=%s\n", link);
    return n > 0 && static_cast<size_t>(n) < size - length + 1;
}
uint64_t phoneHeardRead(const char *path, uint64_t now) {
    const int fd = gui::privateRecordOpen(path, false);
    if (fd < 0) {
        return 0;
    }
    char text[24];
    ssize_t n;
    do {
        n = pread(fd, text, sizeof(text) - 1, 0);
    } while (n < 0 && errno == EINTR);
    close(fd);
    if (n <= 0) {
        return 0;
    }
    text[n] = 0;
    uint64_t ms = 0;
    return !nbt_parse_u64(text, &ms, 0) && ms <= now ? ms : 0;
}
bool phoneHeardWrite(const char *path, uint64_t ms) {
    const int fd = gui::privateRecordOpen(path, true);
    if (fd < 0) {
        return false;
    }
    char text[24];
    const int n = snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(ms));
    const bool ok = n > 0 && pwrite(fd, text, static_cast<size_t>(n), 0) == n && !ftruncate(fd, n);
    return close(fd) == 0 && ok;
}
} // namespace worker
} // namespace nbt
