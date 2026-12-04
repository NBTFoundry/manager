// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_APP_MENU_HPP
#define NBT_GUI_APP_MENU_HPP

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
    void leave(size_t focus);
    bool reset(UiController &ui);
    bool pick(UiController &ui);
    bool enabled() const {
        return enabled_;
    }
    bool picked() const {
        return pickedFrom_ < kAppsMax;
    }
    size_t items(size_t apps) const;
    size_t appAt(size_t position, size_t count) const;
    size_t positionOf(size_t index, size_t count) const;
    bool press(UiController &ui, Key key);
    bool tap(UiController &ui, size_t item, bool hold);
    bool icons() const {
        return icons_;
    }

private:
    void move(size_t from, size_t to);
    void remember(const UiController &ui);
    bool save() const;

    storage::ManagedRoot root_;
    char ids_[kAppsMax][kIdMax + 1] = {};
    size_t savedCount_ = 0;
    unsigned char order_[kAppsMax] = {};
    bool enabled_ = false, icons_ = false, custom_ = false, persistent_ = false;
    size_t pickedFrom_ = kAppsMax;
};

inline unsigned appColumns(size_t count) {
    if (count < 4) {
        return count == 3 ? 3u : 2u;
    }
    // At least two rows when they can both hold two apps. Above ten, use
    // enough rows to stay at five across and balance before scrolling.
    const size_t rows = count <= 10 ? 2 : (count + 4) / 5;
    return static_cast<unsigned>((count + rows - 1) / rows);
}
void appMenuView(const UiController &ui, UiView &view);

} // namespace gui
} // namespace nbt
#endif
