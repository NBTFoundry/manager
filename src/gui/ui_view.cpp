// SPDX-License-Identifier: MPL-2.0
/* The view model (nbt/gui/ui_view.hpp): what one frame shows. */
#include "nbt/gui/ui_view.hpp"
#include "nbt/gui/theme.hpp"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {

const char *screenName(Screen screen) {
    static const char *const names[] = {"loading",
                                        "apps",
                                        "settings",
                                        "pairing",
                                        "review",
                                        "progress",
                                        "result",
                                        "error",
                                        "choice",
                                        "uninstall",
                                        "waiting",
                                        "phone-confirm",
                                        "phones",
                                        "phone-forget",
                                        "restart-idrive",
                                        "status",
                                        "gamepad-test",
                                        "language",
                                        "files",
                                        "file-delete",
                                        "usb-files",
                                        "tools",
                                        "ssh-confirm",
                                        "self-test",
                                        "self-test-run",
                                        "self-test-ask",
                                        "self-test-results",
                                        "restarting",
                                        "settings-sections",
                                        "shortcuts",
                                        "shortcut-pick",
                                        "pair-method"};
    return static_cast<unsigned>(screen) < sizeof(names) / sizeof(names[0]) ? names[screen]
                                                                            : "unknown";
}

void UiView::setErrorMessage(const char *message) {
    *this = UiView();
    screen = Error;
    progress = stepProgress = countdown = modal.progress = -1;
    theme = currentTheme();
    snprintf(title, sizeof(title), "NBT App Manager");
    snprintf(lines[0], sizeof(lines[0]), "%s", message);
    lineCount = 1;
}

void UiView::setLoadingMessage(const char *message) {
    *this = UiView();
    screen = Loading;
    progress = stepProgress = countdown = modal.progress = -1;
    spinner = 1;
    theme = currentTheme();
    snprintf(title, sizeof(title), "NBT App Manager");
    snprintf(lines[0], sizeof(lines[0]), "%s", message);
    lineCount = 1;
}

bool Modal::valid() const {
    return !shown || (itemCount <= kModalItems && progress >= -1 && progress <= 100 &&
                      (!itemCount || focus < itemCount));
}

bool Modal::operator==(const Modal &other) const {
    return shown == other.shown && progress == other.progress && itemCount == other.itemCount &&
           focus == other.focus && !memcmp(title, other.title, sizeof(title)) &&
           !memcmp(text, other.text, sizeof(text)) && !memcmp(items, other.items, sizeof(items));
}

bool UiView::valid() const {
    return lineCount <= kLines && itemCount <= kItems && progress >= -1 && progress <= 100 &&
           stepProgress >= -1 && stepProgress <= 100 && countdown >= -1 && countdown <= 100 &&
           (!stepLabel[0] || (progress >= 0 && stepProgress >= 0)) &&
           (!appViewSelector || (appTiles <= kAppsMax && appTiles + 2 == itemCount)) &&
           (!appGrid || appViewSelector) && (!appPicked || (appViewSelector && focus < appTiles)) &&
           installCount <= 4 && (!installCount || installIndex < installCount) &&
           appNameTick <= 40 && (!itemCount || focus < itemCount) && spinAngle >= 0 &&
           spinAngle < 360 && phoneLink >= PhoneLinkUnknown && phoneLink <= PhoneLinkUsb &&
           modal.valid();
}

bool UiView::operator==(const UiView &other) const {
    return installCard == other.installCard && installIcon == other.installIcon &&
           !strcmp(installName, other.installName) &&
           !strcmp(installVersion, other.installVersion) && installCount == other.installCount &&
           installIndex == other.installIndex &&
           !memcmp(installSteps, other.installSteps, sizeof(installSteps)) &&
           screen == other.screen && focus == other.focus && busy == other.busy &&
           theme == other.theme && phoneLink == other.phoneLink && progress == other.progress &&
           stepProgress == other.stepProgress &&
           !memcmp(stepLabel, other.stepLabel, sizeof(stepLabel)) && spinner == other.spinner &&
           spinAngle == other.spinAngle && lineCount == other.lineCount &&
           itemCount == other.itemCount && !memcmp(title, other.title, sizeof(title)) &&
           !memcmp(code, other.code, sizeof(code)) && !memcmp(lines, other.lines, sizeof(lines)) &&
           !memcmp(items, other.items, sizeof(items)) &&
           !memcmp(itemStyle, other.itemStyle, sizeof(itemStyle)) &&
           !memcmp(itemFlags, other.itemFlags, sizeof(itemFlags)) &&
           !memcmp(itemValue, other.itemValue, sizeof(itemValue)) && depth == other.depth &&
           holdMs == other.holdMs && holdWarn == other.holdWarn && countdown == other.countdown &&
           !strcmp(toast, other.toast) && !strcmp(hint, other.hint) &&
           confirmCard == other.confirmCard && resultLaunch == other.resultLaunch &&
           successArt == other.successArt && padConnected == other.padConnected &&
           padLx == other.padLx && padLy == other.padLy && padRx == other.padRx &&
           padRy == other.padRy && padLt == other.padLt && padRt == other.padRt &&
           padButtons == other.padButtons && padFamily == other.padFamily &&
           !memcmp(statusOk, other.statusOk, sizeof(statusOk)) &&
           !strcmp(statusVersion, other.statusVersion) && waitIcon == other.waitIcon &&
           iconsSerial == other.iconsSerial && appViewSelector == other.appViewSelector &&
           appGrid == other.appGrid && appPicked == other.appPicked && appTiles == other.appTiles &&
           appNameTick == other.appNameTick && motion == other.motion &&
           !strcmp(appControls, other.appControls) &&
           !memcmp(appActive, other.appActive, sizeof(appActive)) &&
           !memcmp(appIcons, other.appIcons, sizeof(appIcons)) && modal == other.modal;
}

} // namespace gui
} // namespace nbt
