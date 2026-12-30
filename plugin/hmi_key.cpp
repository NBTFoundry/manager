// SPDX-License-Identifier: MPL-2.0
#include "hmi_key.hpp"

#include "nbt/capture/back.h"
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

const char kTag[] = "NBTCTL1\n";

bool tagged(const char *text, unsigned long size) {
    return text && size >= sizeof(kTag) - 1 && !memcmp(text, kTag, sizeof(kTag) - 1);
}

/* manager/controller.conf into `text`: its length, or -1. */
long readControllerConf(char *text, unsigned long size) {
    long n = -1;
    const int fd = open("/var/opt/nbt-manager/manager/controller.conf", O_RDONLY | O_NONBLOCK);
    if (fd >= 0) {
        struct stat st;
        n = !fstat(fd, &st) && S_ISREG(st.st_mode) ? read(fd, text, size) : -1;
        close(fd);
    }
    return n;
}

} // namespace

void menuKey(const char *text, unsigned long size, unsigned *instance, unsigned *slot) {
    *instance = 0x03;
    *slot = 0;
    if (!tagged(text, size)) {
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
    leaveWelcome(screen);
}

void leaveWelcome(int screen) {
    if (screen != gui::kWelcomeScreen) {
        return;
    }
    char text[1024];
    const long n = readControllerConf(text, sizeof(text));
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
                 "it, so it goes on to its menu underneath",
                 instance, slot);
    }
}

/* A slot from 0 to 6 at `key`, else `fallback`. */
uint8_t slotValue(const char *text, unsigned long size, const char *key, uint8_t fallback) {
    const long value = lineValue(text, size, key, 10, 1);
    return value >= 0 && value < NBT_CCS_SLOTS ? static_cast<uint8_t>(value) : fallback;
}

/* The first slot that is neither MENU nor BACK (nbt/ccs.h, src/most/ccs.cpp). */
uint8_t optionSlot(uint8_t menu, uint8_t back) {
    uint8_t option = 0;
    while (option == menu || option == back) {
        ++option;
    }
    return option;
}

void keysLayout(const char *text, unsigned long size, nbt_capture_keys_layout *layout) {
    layout->knob_instance = 0x03;
    layout->ccs_instance = 0x01;
    layout->knob_back_slot = layout->ccs_back_slot = 1;
    layout->knob_option_slot = layout->ccs_option_slot = 2;
    if (!tagged(text, size)) {
        return;
    }
    const long knob = lineValue(text, size, "knob_instance=", 16, 2);
    const long ccs = lineValue(text, size, "ccs_instance=", 16, 2);
    layout->knob_instance = knob > 0 ? static_cast<uint8_t>(knob) : layout->knob_instance;
    layout->ccs_instance = ccs > 0 ? static_cast<uint8_t>(ccs) : layout->ccs_instance;
    layout->knob_back_slot = slotValue(text, size, "knob_back_slot=", 1);
    layout->ccs_back_slot = slotValue(text, size, "ccs_back_slot=", 1);
    layout->knob_option_slot =
        optionSlot(slotValue(text, size, "knob_menu_slot=", 0), layout->knob_back_slot);
    layout->ccs_option_slot =
        optionSlot(slotValue(text, size, "ccs_menu_slot=", 0), layout->ccs_back_slot);
}

void keepKnob(bool keep) {
    static bool kept = false;
    if (!keep && !kept) {
        return;
    }
    const nbt_capture_keep_knob_fn knob =
        reinterpret_cast<nbt_capture_keep_knob_fn>(dlsym(RTLD_DEFAULT, NBT_CAPTURE_KNOB_SYMBOL));
    const int rc = knob ? knob(keep ? 1 : 0) : -1;
    if (keep && !kept) {
        nbt_logf(rc == 0 ? "application hold: the knob kept from iDrive's screen"
                         : "application hold: the knob goes on to iDrive's screen too: its capture "
                           "shim cannot keep it (an older one, or none)");
    }
    kept = keep;
}

int keepKeys(bool keep, uint64_t *upMs) {
    static bool kept = false;
    const bool begins = keep && !kept;
    kept = keep;
    *upMs = 0;
    // The shim's own symbols, as for the key above: BACK and OPTION, or from a
    // shim older than 0.40.2 BACK alone.
    const nbt_capture_keep_keys_fn keysFn =
        reinterpret_cast<nbt_capture_keep_keys_fn>(dlsym(RTLD_DEFAULT, NBT_CAPTURE_KEYS_SYMBOL));
    const nbt_capture_keep_back_fn backFn = keysFn
                                                ? NULL
                                                : reinterpret_cast<nbt_capture_keep_back_fn>(
                                                      dlsym(RTLD_DEFAULT, NBT_CAPTURE_BACK_SYMBOL));
    if (!keysFn && !backFn) {
        if (begins) {
            nbt_logf("application hold: BACK and OPTION go on to iDrive: its capture shim cannot "
                     "keep them (an older one, or none: restart the head unit)");
        }
        return -1;
    }
    nbt_capture_keys_layout layout = {0x03, 0x01, 1, 1, 2, 2};
    if (begins) {
        char text[1024];
        const long n = readControllerConf(text, sizeof(text));
        keysLayout(n > 0 ? text : NULL, n > 0 ? static_cast<unsigned long>(n) : 0, &layout);
    }
    int back;
    if (keysFn) {
        back = keysFn(keep ? 1 : 0, begins ? &layout : NULL, upMs);
    } else {
        const nbt_capture_back_layout backLayout = {layout.knob_instance, layout.ccs_instance,
                                                    layout.knob_back_slot, layout.ccs_back_slot};
        back = backFn(keep ? 1 : 0, begins ? &backLayout : NULL, upMs);
    }
    if (begins) {
        if (back < 0) {
            nbt_logf("application hold: BACK and OPTION go on to iDrive (an observing capture "
                     "shim)");
        } else if (keysFn) {
            nbt_logf("application hold: BACK and OPTION kept from iDrive (knob %02x slots %u/%u, "
                     "controller %02x slots %u/%u)",
                     layout.knob_instance, layout.knob_back_slot, layout.knob_option_slot,
                     layout.ccs_instance, layout.ccs_back_slot, layout.ccs_option_slot);
        } else {
            nbt_logf("application hold: BACK kept from iDrive (knob %02x slot %u, controller %02x "
                     "slot %u); OPTION goes on to iDrive: its capture shim is older (restart the "
                     "head unit)",
                     layout.knob_instance, layout.knob_back_slot, layout.ccs_instance,
                     layout.ccs_back_slot);
        }
    }
    return back;
}

} // namespace plugin
} // namespace nbt
