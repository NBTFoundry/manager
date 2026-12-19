// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/theme.hpp"

#include "nbt/log.h"
#include "nbt/manager_settings.h"
#include "nbt/ui/motion.hpp"

#include <errno.h>

namespace nbt {
namespace gui {
namespace {

int current; // a model::Theme
int currentCar = -1;

} // namespace

static_assert(model::kThemeCount == ui::kThemes &&
                  static_cast<int>(model::ThemeMini) == ui::kThemeMini &&
                  static_cast<int>(model::ThemeSupra) == ui::kThemeSupra,
              "model::Theme follows nbt::ui::Theme");

const Palette &palette(int theme) {
    return ui::palette(model::themeCode(theme) ? static_cast<ui::Theme>(theme) : ui::kThemeBmw);
}

void setCurrentTheme(model::Theme theme) {
    current = model::themeCode(theme) ? theme : model::ThemeBmw;
}

model::Theme currentTheme() {
    return static_cast<model::Theme>(current);
}

void setCurrentCarTheme(int theme) {
    currentCar = model::themeCode(theme) ? theme : -1;
}

int currentCarTheme() {
    return currentCar;
}

void ThemeWatch::start(const char *root, const char *carPath) {
    char error[160];
    ready_ = root && !nbt_fs_init(&fs_, root, error, sizeof(error));
    car_ = model::themeCarRead(carPath);
    setCurrentCarTheme(car_);
    apply(true);
}

void ThemeWatch::poll(uint64_t nowMs) {
    if (ready_ && nowMs >= nextMs_) {
        nextMs_ = nowMs + 1000;
        apply(false);
    }
}

void ThemeWatch::refresh(uint64_t nowMs) {
    if (ready_) {
        nextMs_ = nowMs + 1000;
        apply(false);
    }
}

void ThemeWatch::apply(bool log) {
    int choice = model::kThemeAuto;
    if (ready_ && model::themeSettingLoad(&fs_, choice) && log) {
        nbt_logf("theme setting unreadable (errno %d); automatic", errno);
    }
    const model::Theme theme = model::themeEffective(choice, car_);
    if (log || theme != currentTheme()) {
        nbt_logf("theme %s, car %s, shown %s", model::themeSettingCode(choice),
                 model::themeCode(car_) ? model::themeCode(car_) : "unknown",
                 model::themeCode(theme));
    }
    setCurrentTheme(theme);
    // The Animations setting, read with it: off stills every screen.
    ui::set_motion(!ready_ || nbt_manager_motion(&fs_));
}

} // namespace gui
} // namespace nbt
