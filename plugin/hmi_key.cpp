// SPDX-License-Identifier: MPL-2.0
#include "hmi_key.hpp"

#include "nbt/capture/key.h"
#include "nbt/gui/phone_show.hpp"
#include "nbt/log.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace plugin {
namespace {

/* "key=" at a line's start followed by `digits` digits in `base` and the line's
 * end; -1 when absent or malformed. */
long lineValue(const char *text, unsigned long size, const char *key, int base, unsigned digits) {
    const unsigned long keyLength = strlen(key);
    for (unsigned long at = 0; at < size;) {
        unsigned long end = at;
        while (end < size && text[end] != '\n') {
            ++end;
        }
        if (end - at == keyLength + digits && !memcmp(text + at, key, keyLength)) {
            long value = 0;
            for (unsigned long i = at + keyLength; i < end; ++i) {
                const char c = text[i];
                const int digit = c >= '0' && c <= '9'   ? c - '0'
                                  : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                  : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                         : 99;
                if (digit >= base) {
                    return -1;
                }
                value = value * base + digit;
            }
            return value;
        }
        at = end + 1;
    }
    return -1;
}

} // namespace

void menuKey(const char *text, unsigned long size, unsigned *instance, unsigned *slot) {
    *instance = 0x03;
    *slot = 0;
    static const char kTag[] = "NBTCTL1\n";
    if (!text || size < sizeof(kTag) - 1 || memcmp(text, kTag, sizeof(kTag) - 1)) {
        return;
    }
    const long knob = lineValue(text, size, "knob_instance=", 16, 2);
    const long menu = lineValue(text, size, "knob_menu_slot=", 10, 1);
    if (knob > 0) {
        *instance = static_cast<unsigned>(knob);
    }
    if (menu >= 0 && menu <= 6) {
        *slot = static_cast<unsigned>(menu);
    }
}

void shownOver(int screen) {
    nbt_logf("phone wake: the manager shown over iDrive's screen %d, iDrive left there", screen);
    if (screen != gui::kWelcomeScreen) {
        return;
    }
    char text[1024];
    long n = -1;
    const int fd = open("/var/opt/nbt-manager/manager/controller.conf", O_RDONLY | O_NONBLOCK);
    if (fd >= 0) {
        struct stat st;
        n = !fstat(fd, &st) && S_ISREG(st.st_mode) ? read(fd, text, sizeof(text)) : -1;
        close(fd);
    }
    unsigned instance = 0, slot = 0;
    menuKey(n > 0 ? text : NULL, n > 0 ? static_cast<unsigned long>(n) : 0, &instance, &slot);
    // The shim's own symbol: it is loaded into iDrive before the plugin.
    const nbt_capture_press_key_fn press =
        reinterpret_cast<nbt_capture_press_key_fn>(dlsym(RTLD_DEFAULT, NBT_CAPTURE_KEY_SYMBOL));
    if (!press) {
        nbt_logf("phone wake: iDrive stays on its welcome screen: its capture shim cannot hand it "
                 "a key (an older one, or none: restart the head unit)");
    } else if (press(instance, slot) != 0) {
        nbt_logf("phone wake: iDrive stays on its welcome screen: the capture shim refused the "
                 "MENU press");
    } else {
        nbt_logf("phone wake: iDrive on its welcome screen; MENU (knob %02x, slot %u) handed to "
                 "it, so it goes on to its menu under the manager",
                 instance, slot);
    }
}

} // namespace plugin
} // namespace nbt
