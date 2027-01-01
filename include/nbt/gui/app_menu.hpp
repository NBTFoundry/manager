// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_APP_MENU_HPP
#define NBT_GUI_APP_MENU_HPP

#include "nbt/gui/file_work.hpp"
#include "nbt/gui/ui_view.hpp"
#include "nbt/storage/managed_root.hpp"

namespace nbt {
namespace gui {

class UiController;

/* The GUI owns presentation order. The worker's app indices continue to
 * address the inventory, running statuses, and lifecycle requests. */
class AppMenu {
public:
    void start(const char *root);
    void reconcile(UiController &ui);
    /* Each turn: new applications are ordered by name once their names are read, and an
     * order that could not be written, slower than its key, is said then. */
    void poll(UiController &ui);
    void leave(size_t focus);
    bool reset(UiController &ui);
    bool pick(UiController &ui);
    bool enabled() const {
        return enabled_;
    }
    bool picked() const {
        return pickedFrom_ < kAppsMax;
    }
    /* Picked up, not moved yet: where OPTION is iDrive's, a push opens its settings. */
    bool settingsPush(size_t focus) const;
    /* Holding the knob does something with so many applications. */
    bool canPick(size_t apps) const;
    size_t items(size_t apps) const;
    size_t appAt(size_t position, size_t count) const;
    size_t positionOf(size_t index, size_t count) const;
    bool press(UiController &ui, Key key);
    bool tap(UiController &ui, size_t item, bool hold);
    bool icons() const {
        return icons_;
    }
    /* The list still says what OPTION and holding do (app_hint.hpp). */
    bool hint() const {
        return hint_;
    }

private:
    void move(size_t from, size_t to);
    void remember(const UiController &ui);
    /* False: not written. One still being written on a slow disk counts as written. */
    bool save();
    bool saveFailed();

    std::shared_ptr<storage::ManagedRoot> root_; // the file thread's too
    FileJobRef saving_;
    bool unnamed_ = false; // ordered before every name was known
    char ids_[kAppsMax][kIdMax + 1] = {};
    size_t savedCount_ = 0;
    unsigned char order_[kAppsMax] = {};
    bool enabled_ = false, icons_ = false, custom_ = false, persistent_ = false, hint_ = true;
    size_t pickedFrom_ = kAppsMax;
};

inline unsigned appColumns(size_t count) {
    return count == 0 ? 1u : count < 5 ? static_cast<unsigned>(count) : 5u;
}
void appMenuView(const UiController &ui, UiView &view);

} // namespace gui
} // namespace nbt
#endif
