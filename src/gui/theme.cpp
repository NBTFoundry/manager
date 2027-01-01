// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/theme.hpp"

#include "nbt/log.h"
#include "nbt/manager_settings.h"
#include "nbt/ui/motion.hpp"

#include <errno.h>
#include <new>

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

class ThemeWatch::Settings : public FileJob {
public:
    explicit Settings(const nbt_fs &fs) : fs_(fs) {
    }
    void run() {
        errno = 0;
        error = model::themeSettingLoad(&fs_, choice) ? errno : 0;
        motion = nbt_manager_motion(&fs_) != 0; // the Animations setting: off stills every screen
    }
    int choice = model::kThemeAuto, error = 0;
    bool motion = true;

private:
    nbt_fs fs_;
};

void ThemeWatch::start(const char *root, const char *carPath) {
    char error[160];
    ready_ = root && !nbt_fs_init(&fs_, root, error, sizeof(error));
    car_ = model::themeCarRead(carPath);
    setCurrentCarTheme(car_);
    reading_.reset();
    int choice = model::kThemeAuto;
    bool motion = true;
    if (ready_) { // before the first frame: waited for
        Settings settings(fs_);
        settings.run();
        choice = settings.choice;
        motion = settings.motion;
        if (settings.error) {
            nbt_logf("theme setting unreadable (errno %d); automatic", settings.error);
        }
    }
    show(choice, motion, true);
}

void ThemeWatch::poll(uint64_t nowMs) {
    if (ready_ && nowMs >= nextMs_ && !reading_) {
        nextMs_ = nowMs + 1000;
        read();
    }
    if (fileDone(reading_)) { // late: a slow disk
        apply();
    }
}

void ThemeWatch::refresh(uint64_t nowMs) {
    if (ready_) {
        nextMs_ = nowMs + 1000;
        read(); // again, over one under way: that one may have read the old setting
    }
}

void ThemeWatch::read() {
    reading_.reset(new (std::nothrow) Settings(fs_));
    if (reading_) {
        filePost(reading_);
        if (fileWait(reading_)) {
            apply();
        }
    }
}

void ThemeWatch::apply() {
    const Settings &settings = static_cast<const Settings &>(*reading_);
    show(settings.choice, settings.motion, false);
    reading_.reset();
}

void ThemeWatch::show(int choice, bool motion, bool log) {
    const model::Theme theme = model::themeEffective(choice, car_);
    if (log || theme != currentTheme()) {
        nbt_logf("theme %s, car %s, shown %s", model::themeSettingCode(choice),
                 model::themeCode(car_) ? model::themeCode(car_) : "unknown",
                 model::themeCode(theme));
    }
    setCurrentTheme(theme);
    ui::set_motion(motion);
}

} // namespace gui
} // namespace nbt
