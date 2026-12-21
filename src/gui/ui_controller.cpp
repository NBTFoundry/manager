// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/ui_controller.hpp"

#include "nbt/core/secure.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/files_ui.hpp"
#include "nbt/gui/phone_ui.hpp"
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/gui/wifi_code.hpp"
#include "nbt/log.h"
#include "nbt/most_input.h"
#include "nbt/util.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace gui {

UiController::UiController()
    : screen(Loading), interfaceName(), port(0), version(), apps(), appCount(0), appStatus(),
      running(), app(), target(), stopping(0), settingsApp(), liveSettings(0), settings(),
      settingIndex(0), settingValue(), holding(0), holdIndex(0), holdMs(0), holdFired(0),
      clockMs(0), focus(0), status(), review(), host(), message(), detail(), notice(),
      captureNote(), queued(0), outstanding(0), fatal(0), exitRequested(0), handover(0),
      nextPollMs(0), pairingDeadlineMs(0), pairingLeftS(0), connected(0), loggedScreen(Loading),
      loggedConnected(0), wifiSsid(), facts(), wifiPass() {
}

UiController::~UiController() {
    core::secureClear(host, sizeof(host));
}

void UiController::clearSecrets() {
    wifiPass.wipe();
    core::secureClear(host, sizeof(host));
    core::secureClear(wifiSsid, sizeof(wifiSsid));
}

void UiController::go(Screen nextScreen) {
    appMenu.leave(focus);
    if ((screen == Pairing || screen == Waiting || screen == PairMethod) && nextScreen != Pairing &&
        nextScreen != Waiting && nextScreen != PairMethod) {
        clearSecrets();
    }
    if (nextScreen != RestartIdrive) {
        restartFromTools = 0; // the restart asks from Tools otherwise (tools_ui.hpp)
        restartRename = 0;
        restartFromShortcuts = 0;
    }
    if (nextScreen != Apps && nextScreen != Loading) {
        launching[0] = 0; // a shortcut's start ended elsewhere: an error, an install question
    }
    if (nextScreen == Review) {
        // A stop asked from the menu ends behind the install question: its
        // outcome is read on the menu only, and would keep every key ignored.
        stopping = 0;
        stopNote[0] = 0;
    }
    screen = nextScreen;
    ++viewSerial;
    focus = 0;
    holding = 0;
    resetOrderConfirm = false;
    resetOrderFocus = 0;
}

void UiController::mainMenu(size_t index) {
    go(Apps);
    focus = appMenu.positionOf(index, appCount);
    app[0] = 0;
    memset(&review, 0, sizeof(review));
    if (!queued) {
        queued = R_RUNNING;
    }
}

bool UiController::managerSettings() const {
    return !strcmp(settingsApp, "manager");
}

void UiController::applyLanguage() {
    setCurrentLanguage(model::languageEffective(languageChoice, carLanguage));
}

size_t UiController::appIndex(const char *name) const {
    for (size_t i = 0; i < appCount; ++i) {
        if (!strcmp(apps[i], name)) {
            return i;
        }
    }
    return appCount;
}

bool UiController::stopEntry() const {
    const size_t i = appIndex(settingsApp);
    return !managerSettings() && runs(i);
}

void UiController::leaveSettings() {
    const size_t i =
        managerSettings() ? appCount : appIndex(settingsApp); // Settings follows the apps
    mainMenu(i <= appCount ? i : 0);
    message[0] = 0;
}

void UiController::leaveSession(const char *msg) {
    mainMenu(appCount);
    queued = R_CANCEL;
    ViewBuilder::formatText(message, sizeof(message), "%s", msg);
}

void UiController::showResult(const char *msg, const char *detailText, int kind) {
    go(Result);
    resultKind = kind;
    resultSinceMs = clockMs;
    resultStay = 0;
    ViewBuilder::formatText(message, sizeof(message), "%s", msg);
    ViewBuilder::formatText(detail, sizeof(detail), "%s", detailText ? detailText : "");
}

void UiController::fail(int isFatal, const char *msg) {
    go(Error);
    fatal = isFatal;
    queued = R_NONE;
    stopping = 0;
    if (isFatal) {
        outstanding = R_NONE;
    }
    ViewBuilder::formatText(message, sizeof(message), "%s", msg);
    detail[0] = 0;
}

size_t UiController::itemCount() const {
    switch (screen) {
    case Apps:
        return appMenu.items(appCount);
    case Settings: {
        const size_t n = managerSettings() ? managerEntry(kManagerEntries) : uninstallItem() + 1;
        return n ? n : 1;
    }
    case Choice:
        return settingIndex < settings.count ? settings.items[settingIndex].choice_count : 0;
    case LanguagePick: // Automatic, then each language
        return 1 + model::kLanguageCount;
    case Result:
        return resultCanLaunch() ? 2u : 1u;
    case Pairing:
    case Error:
    case Status: // Test the gamepad
        return 1;
    case Tools: // Restart head unit, Enable SSH
    case Waiting:
    case PhoneConfirm:
    case PhoneForget:
    case RestartIdrive:
    case Uninstall:
    case SshConfirm:
        return 2;
    case Review: // a batch's rows, Cancel, then Install all once listed
        return inBatch() ? batchRows() + (batch.count ? 2u : 1u) : 2u;
    case PairMethod:
        return pairMethodCount(*this);
    case Phones:
        return phoneCount;
    case SettingsSections:
        return kSettingsSections + (appMenu.enabled() ? 1u : 0u);
    case Shortcuts:
    case ShortcutPick:
        return shortcutItemCount(*this);
    default: // the self test's and the files screens, else none
        return selfTestScreen(screen) ? selfTestItemCount(*this) : filesItemCount(*this);
    }
}

bool UiController::inputBusy() const {
    auto blocks = [this](int kind) {
        const bool background = screen == Apps && (kind == R_RUNNING || kind == R_SERVICES ||
                                                   kind == R_PHONE_STATUS || kind == R_STATUS);
        return kind != R_NONE && !background;
    };
    return blocks(queued) || blocks(outstanding);
}

/* Busy with polls only: nothing the user asked for is under way. */
bool UiController::pollBusy() const {
    auto poll = [](int kind) {
        return kind == R_NONE || kind == R_RUNNING || kind == R_SERVICES ||
               kind == R_PHONE_STATUS || kind == R_STATUS || kind == R_FILES_USB;
    };
    return inputBusy() && poll(queued) && poll(outstanding);
}

void UiController::replayDeferred(uint64_t nowMs) {
    if (!deferred || inputBusy()) {
        if (deferred && nowMs - deferredMs > kDeferMs) {
            deferred = false;
        }
        return;
    }
    deferred = false;
    if (screen == deferredScreen && focus == deferredFocus && viewSerial == deferredSerial &&
        nowMs - deferredMs <= kDeferMs && !stopping) {
        (void)press(deferredKey);
    }
}

core::Status UiController::init(const char *interfaceValue, unsigned portNumber) {
    if (!interfaceValue || !nbt_token_valid(interfaceValue, sizeof(interfaceName) - 1, 0) ||
        portNumber > 65535) {
        return core::Status::error(EINVAL, "invalid session interface");
    }
    clearSecrets();
    memset(apps, 0, sizeof(apps));
    memset(appStatus, 0, sizeof(appStatus));
    memset(running, 0, sizeof(running));
    memset(app, 0, sizeof(app));
    memset(target, 0, sizeof(target));
    memset(settingsApp, 0, sizeof(settingsApp));
    memset(settingValue, 0, sizeof(settingValue));
    memset(message, 0, sizeof(message));
    memset(detail, 0, sizeof(detail));
    memset(notice, 0, sizeof(notice));
    resetTransientState();
    settings = nbt_settings();
    status = WorkerStatus();
    review = WorkerStatus();
    arriving = WorkerStatus();
    appCount = 0;
    stopping = 0;
    liveSettings = 0;
    settingIndex = 0;
    holding = 0;
    holdIndex = 0;
    holdMs = 0;
    holdFired = 0;
    clockMs = 0;
    focus = 0;
    queued = R_LIST;
    outstanding = R_NONE;
    fatal = 0;
    exitRequested = 0;
    handover = 0;
    restartFromTools = 0;
    resultKind = 0;
    nextPollMs = 0;
    pairingDeadlineMs = 0;
    pairingLeftS = 0;
    connected = 0;
    strcpy(interfaceName, interfaceValue);
    port = portNumber;
    strcpy(version, "dev");
    screen = Loading;
    return core::Status();
}

void UiController::setVersion(const char *value) {
    if (value && nbt_token_valid(value, kVersionMax, NBT_TOKEN_UPPER | NBT_TOKEN_DOT)) {
        strcpy(version, value);
    } else {
        strcpy(version, "dev");
    }
}

core::Status UiController::view(UiView &viewRef) const {
    return ViewBuilder::build(*this, viewRef);
}

core::Status UiController::pairingLink(core::Span<char> output) const {
    char *out = output.data();
    const size_t size = output.size();
    if (!out || !size || screen != Pairing || phoneUsb || !hasWifi()) {
        return core::Status::error(EPERM, "Wi-Fi code unavailable");
    }
    return wifiCodeText(wifiSsid, wifiPass.data(), output);
}

bool UiController::installing() const {
    return screen == Progress || outstanding == R_APPROVE || queued == R_APPROVE;
}

int UiController::home() {
    if (installing() || screen == Restarting) {
        return 0;
    }
    exitRequested = 1;
    return 1;
}

int UiController::readInputFd(int fd, bool apply) {
    static const struct {
        unsigned char code;
        const char *name;
    } kNames[] = {{NBT_INPUT_UP, "up"},         {NBT_INPUT_DOWN, "down"},
                  {NBT_INPUT_SELECT, "select"}, {NBT_INPUT_BACK, "back"},
                  {NBT_INPUT_HOME, "menu"},     {NBT_INPUT_RELEASE, "release"},
                  {NBT_INPUT_OPTION, "option"}, {NBT_INPUT_OPTION_RELEASE, "option release"}};
    unsigned char byte = 0;
    ssize_t n = 0;
    int count = 0;
    while ((n = read(fd, &byte, 1)) == 1) {
        const char *name = "unknown";
        for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i) {
            if (kNames[i].code == byte) {
                name = kNames[i].name;
            }
        }
        ++count;
        nbt_logf("input %s%s", name, apply ? "" : " (ignored: hidden)");
        if (!apply) {
#if NBT_WAL_DISPLAY
            ignoredBack = ignoredBack || byte == NBT_INPUT_BACK;
            ignoredMenu = ignoredMenu || byte == NBT_INPUT_HOME;
#endif
            continue;
        }
        if (byte == NBT_INPUT_UP || byte == NBT_INPUT_DOWN || byte == NBT_INPUT_SELECT ||
            byte == NBT_INPUT_BACK || byte == NBT_INPUT_OPTION) {
            press(byte == NBT_INPUT_UP       ? KeyUp
                  : byte == NBT_INPUT_DOWN   ? KeyDown
                  : byte == NBT_INPUT_SELECT ? KeySelect
                  : byte == NBT_INPUT_BACK   ? KeyBack
                                             : KeyOption);
        } else if (byte == NBT_INPUT_HOME) {
            home();
        } else if (byte == NBT_INPUT_RELEASE) {
            release(KeySelect);
        } else if (byte == NBT_INPUT_OPTION_RELEASE) {
            release(KeyOption);
        }
    }
    return n == 0 ? -1 : count;
}

} // namespace gui
} // namespace nbt
