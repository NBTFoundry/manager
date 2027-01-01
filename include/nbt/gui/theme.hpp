// SPDX-License-Identifier: MPL-2.0
/* The colours of the manager's screen, one palette per theme
 * (nbt/model/theme.hpp). The theme shown is process state, as the language
 * (text.hpp): ThemeWatch loads the Theme setting and the car's make when
 * the GUI starts, then checks the setting once a second, so a change made
 * in Settings or from a phone shows at once. */
#ifndef NBT_GUI_THEME_HPP
#define NBT_GUI_THEME_HPP

#include "nbt/fs.h"
#include "nbt/gui/file_work.hpp"
#include "nbt/model/theme.hpp"
#include "nbt/ui/theme.hpp"

#include <stdint.h>

namespace nbt {
namespace gui {

/* A theme's colours and shapes: the SDK kit's palettes (nbt/ui/theme.hpp),
 * in model::Theme's order. */
typedef ui::Palette Palette;

/* The palette of a model::Theme; BMW's for a value out of range. */
const Palette &palette(int theme);

void setCurrentTheme(model::Theme theme);
model::Theme currentTheme();
void setCurrentCarTheme(int theme);
int currentCarTheme();

class ThemeWatch {
public:
    ThemeWatch() : fs_(), ready_(false), car_(-1), nextMs_(0) {
    }
    /* `root`: the manager root (manager/theme); `carPath`: the car's CarPlay
     * configuration, NULL for none. Sets the theme before the first frame. */
    void start(const char *root, const char *carPath);
    void poll(uint64_t nowMs);
    void refresh(uint64_t nowMs);
    int carTheme() const {
        return car_;
    }

private:
    class Settings; // read on the file thread
    void read();
    void apply();
    void show(int choice, bool motion, bool log);

    nbt_fs fs_;
    bool ready_;
    int car_; // the car's make as a model::Theme; -1 unknown
    uint64_t nextMs_;
    FileJobRef reading_; // none: nothing asked for
};

} // namespace gui
} // namespace nbt

#endif
