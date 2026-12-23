// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_menu.hpp"

#include "nbt/gui/app_hint.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/menu_keys.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/log.h"
#include "nbt/platform/unit.hpp"
#include "nbt/storage/durable_text.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

namespace nbt {
namespace gui {
namespace {

const size_t kRecordSize = 6 + kAppsMax * (kIdMax + 1);

char *line(char *&next) {
    char *value = next;
    char *end = strchr(value, '\n');
    if (!end) {
        return NULL;
    }
    *end = 0;
    next = end + 1;
    return value;
}

const char *name(const char *id) {
    const unsigned char artwork = appIcon(id);
    return artwork ? appIconName(artwork) : id;
}

} // namespace

void AppMenu::start(const char *root) {
    appIconsStart(root);
    enabled_ = icons_ = true;
    custom_ = false;
    savedCount_ = 0;
    pickedFrom_ = kAppsMax;
    persistent_ = root != NULL;
    hint_ = true;
    if (!root || !root_.initialize(root).ok()) {
        return;
    }
    hint_ = appHintDue(root_);
    auto file = root_.open(NBT_FS_MANAGER_APP_MENU, "manager", NULL, NBT_FS_READ);
    if (!file.get()) {
        return;
    }
    char record[kRecordSize + 1];
    size_t used = 0;
    while (used < sizeof(record)) {
        const ssize_t n = read(file.value().get(), record + used, sizeof(record) - used);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            return;
        }
        if (!n) {
            break;
        }
        used += static_cast<size_t>(n);
    }
    if (!used || used > kRecordSize || memchr(record, 0, used)) {
        return;
    }
    record[used] = 0;
    char *next = record;
    const char *mode = line(next);
    if (!mode || (strcmp(mode, "icons") && strcmp(mode, "list"))) {
        return;
    }
    size_t count = 0;
    while (*next) {
        const char *id = line(next);
        if (!id || !nbt_token_valid(id, kIdMax, 0) || count == kAppsMax) {
            return;
        }
        for (size_t i = 0; i < count; ++i) {
            if (!strcmp(ids_[i], id)) {
                return;
            }
        }
        strcpy(ids_[count++], id);
    }
    icons_ = !strcmp(mode, "icons");
    savedCount_ = count;
    custom_ = count != 0;
}

bool AppMenu::save() const {
    if (!persistent_) {
        return true;
    }
    char record[kRecordSize];
    const char *mode = icons_ ? "icons\n" : "list\n";
    size_t used = strlen(mode);
    memcpy(record, mode, used);
    for (size_t i = 0; i < savedCount_; ++i) {
        const size_t len = strlen(ids_[i]);
        memcpy(record + used, ids_[i], len);
        used += len;
        record[used++] = '\n';
    }
    const core::Status result =
        storage::DurableText::replace(root_, NBT_FS_MANAGER_APP_MENU_NEXT, NBT_FS_MANAGER_APP_MENU,
                                      "manager", core::Span<const char>(record, used));
    if (!result.ok()) {
        nbt_logf("app menu: cannot save preferences (errno %d)", result.code());
    }
    return result.ok();
}

void AppMenu::remember(const UiController &ui) {
    savedCount_ = ui.appCount;
    for (size_t i = 0; i < savedCount_; ++i) {
        strcpy(ids_[i], ui.apps[order_[i]]);
    }
    custom_ = savedCount_ != 0;
}

void AppMenu::reconcile(UiController &ui) {
    if (!enabled_) {
        return;
    }
    pickedFrom_ = kAppsMax;
    bool seen[kAppsMax] = {};
    size_t filled = 0;
    for (size_t i = 0; i < savedCount_; ++i) {
        const size_t index = ui.appIndex(ids_[i]);
        if (index < ui.appCount) {
            order_[filled++] = static_cast<unsigned char>(index);
            seen[index] = true;
        }
    }
    const bool changed = filled != savedCount_ || filled != ui.appCount;
    const size_t firstNew = filled;
    for (size_t i = 0; i < ui.appCount; ++i) {
        if (seen[i]) {
            continue;
        }
        size_t at = filled++;
        const char *label = name(ui.apps[i]);
        while (at > firstNew && strcasecmp(name(ui.apps[order_[at - 1]]), label) > 0) {
            order_[at] = order_[at - 1];
            --at;
        }
        order_[at] = static_cast<unsigned char>(i);
    }
    if (custom_ && changed) {
        remember(ui);
        (void)save();
    }
}

bool AppMenu::reset(UiController &ui) {
    savedCount_ = 0;
    custom_ = false;
    reconcile(ui);
    return save();
}

bool AppMenu::settingsPush(size_t focus) const {
    return !platform::unit().starterCfg && pickedFrom_ == focus;
}

bool AppMenu::canPick(size_t apps) const {
    return apps >= (platform::unit().starterCfg ? 2u : 1u);
}

bool AppMenu::pick(UiController &ui) {
    if (!enabled_ || !canPick(ui.appCount) || ui.focus >= ui.appCount || picked()) {
        return false;
    }
    pickedFrom_ = ui.focus;
    return true;
}

void AppMenu::move(size_t from, size_t to) {
    const unsigned char picked = order_[from];
    while (from != to) {
        const size_t next = from < to ? from + 1 : from - 1;
        order_[from] = order_[next];
        from = next;
    }
    order_[to] = picked;
}

void AppMenu::leave(size_t focus) {
    if (picked() && focus < kAppsMax) {
        move(focus, pickedFrom_);
    }
    pickedFrom_ = kAppsMax;
}

size_t AppMenu::items(size_t apps) const {
    return apps + (enabled_ ? 2u : 1u);
}

size_t AppMenu::appAt(size_t position, size_t count) const {
    return enabled_ && position < count ? order_[position] : position;
}

size_t AppMenu::positionOf(size_t index, size_t count) const {
    if (index >= count) {
        return count;
    }
    for (size_t i = 0; i < count; ++i) {
        if (appAt(i, count) == index) {
            return i;
        }
    }
    return 0;
}

bool AppMenu::press(UiController &ui, Key key) {
    if (!enabled_) {
        return false;
    }
    size_t &focus = ui.focus;
    const size_t count = ui.appCount;
    if (picked()) {
        if (key == KeyUp || key == KeyDown) {
            const size_t to = key == KeyUp ? (focus ? focus - 1 : 0) : focus + 1;
            if (to < count) {
                move(focus, to);
                focus = to;
            }
        } else if (key == KeyBack) {
            const size_t old = focus;
            focus = pickedFrom_;
            leave(old);
        } else if (key == KeySelect) {
            if (pickedFrom_ != focus) {
                remember(ui);
                if (!save()) {
                    ui.showToast(text(T_CANNOT_SAVE_SETTING));
                }
            }
            const bool settings = settingsPush(focus);
            pickedFrom_ = kAppsMax;
            if (settings) {
                (void)optionKey(ui);
            }
        }
        return true;
    }
    const size_t selector = items(count) - 1;
    if (key == KeyUp || key == KeyDown) {
        ui.holding = 0;
        // Traverse apps, then the header left to right: selector, Settings.
        size_t position = focus < count ? focus : focus == selector ? count : selector;
        position = key == KeyUp ? (position ? position - 1 : selector)
                                : (position == selector ? 0 : position + 1);
        focus = position < count ? position : position == count ? selector : count;
        return true;
    }
    if (key != KeySelect || focus != selector) {
        return false;
    }
    if (ui.inputBusy() || ui.stopping) {
        return true;
    }
    ui.holding = 0;
    icons_ = !icons_;
    if (!save()) {
        ui.showToast(text(T_CANNOT_SAVE_SETTING));
    }
    return true;
}

bool AppMenu::tap(UiController &ui, size_t item, bool hold) {
    if (!enabled_) {
        return false;
    }
    if (ui.trialSinceMs || ui.launching[0] || item >= items(ui.appCount)) {
        return true;
    }
    ui.holding = 0;
    if (picked()) {
        if (item < ui.appCount) {
            move(ui.focus, item);
            ui.focus = item;
            (void)press(ui, KeySelect);
        }
        return true;
    }
    ui.focus = item;
    if (hold) {
        if (!ui.inputBusy() && !ui.stopping) {
            (void)pick(ui);
        }
        return true;
    }
    ui.press(KeySelect);
    ui.release(KeySelect);
    return true;
}

} // namespace gui
} // namespace nbt
