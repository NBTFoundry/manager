// SPDX-License-Identifier: MPL-2.0
/* The manager GUI's view model: what one frame shows, built from the
 * controller (view_builder.hpp) and drawn by the renderer. */
#ifndef NBT_GUI_UI_VIEW_HPP
#define NBT_GUI_UI_VIEW_HPP

#include "nbt/bridge.h"
#include "nbt/fs.h"

#include <stddef.h>

namespace nbt {
namespace gui {

static const size_t kAppStatusMax = NBT_BRIDGE_STATUS_MAX;
static const size_t kIdMax = 48;
/* Bytes of UTF-8 in a title, line or dialog text: translated texts are longer
 * than English ones, and a Chinese or Japanese character takes three bytes.
 * The renderer cuts what does not fit the panel (src/gui/text/en.txt). */
static const size_t kTextMax = 128;
/* An item: an application with its status ("name  (status)"), or a text. */
static const size_t kItemTextMax =
    kIdMax + kAppStatusMax + 4 > kTextMax ? kIdMax + kAppStatusMax + 4 : kTextMax;
/* Display columns of a line before a long reason wraps (ViewBuilder). */
static const size_t kWrapColumns = 52;
static const size_t kLines = 6;
static const size_t kAppsMax = NBT_APP_LIST_MAX;
static const size_t kItems = kAppsMax + 3;
static const size_t kModalItems = 2;
static const size_t kValueMax = 95; // what a row says at its right end

enum Screen {
    Loading,
    Apps,
    Settings,
    Pairing,
    Review,
    Progress,
    Result,
    Error,
    Choice,
    Uninstall,
    Waiting,
    PhoneConfirm,
    Phones,
    PhoneForget,
    RestartIdrive,
    Status,           // Settings > Status (status_page.hpp)
    GamepadTest,      // its gamepad test
    LanguagePick,     // Settings > Language (language_ui.hpp)
    Files,            // an application's files (files_ui.hpp)
    FileDelete,       // Delete <file>?
    UsbFiles,         // its files on USB sticks
    Tools,            // Settings > Tools (tools_ui.hpp): restart the head unit, enable SSH
    SshConfirm,       // Enable SSH?
    SelfTest,         // Settings > Self test (selftest_ui.hpp)
    SelfTestRun,      // preparing, running an application, reporting
    SelfTestAsk,      // the colour bars, the beeps
    SelfTestResults,  // what did not pass
    Restarting,       // the manager or the head unit restarts: a dialog, no input (restart_ui.hpp)
    SettingsSections, // the manager's Settings: its sections (settings_sections.hpp)
    Shortcuts,        // Settings > App shortcuts (shortcut_ui.hpp)
    ShortcutPick,     // one entry: its application, Move up, Move down
    PairMethod,
};
enum Key { KeyUp, KeyDown, KeySelect, KeyBack, KeyOption };
enum ItemStyle { ItemEntry, ItemAction };

const char *screenName(Screen screen);

struct Modal {
    int shown;
    char title[kTextMax + 1];
    char text[kTextMax + 1];
    int progress;
    char items[kModalItems][kTextMax + 1];
    size_t itemCount;
    size_t focus;

    bool valid() const;
    bool operator==(const Modal &other) const;
};

/* How a phone reaches the car, drawn at the title row's right end
 * (PROTOCOL.md, PHONE STATUS); unknown until the worker says. */
enum PhoneLink { PhoneLinkUnknown, PhoneLinkNone, PhoneLinkWifi, PhoneLinkUsb };

struct UiView {
    Screen screen;
    char title[kTextMax + 1];
    char code[8]; // a pairing code, drawn large and highlighted ("123 456")
    char lines[kLines][kTextMax + 1];
    size_t lineCount;
    char items[kItems][kItemTextMax + 1];
    unsigned char itemStyle[kItems];
    unsigned char itemFlags[kItems];       // ui::ItemFlag bits
    char itemValue[kItems][kValueMax + 1]; // at a row's right end: a section's settings
    size_t itemCount;
    size_t focus;
    int busy;
    int progress;
    /* The install screen's second bar, under `progress` (the whole install):
     * the step under way, named by `stepLabel`; drawn when that is set. */
    int stepProgress;
    char stepLabel[kTextMax + 1];
    /* A wait with nothing to choose (an App shortcut starting its application):
     * the lines centred, a spinner under them turned to `spinAngle` degrees. */
    int spinner;
    int spinAngle;
    unsigned char waitIcon; // over such a wait's lines: the starting application's icon
    /* What moves by itself (screen_motion.hpp): how deep in the menus the
     * screen is (a deeper one comes in from the right), how long the focused
     * application must still be held to be picked up (0: not held), and how
     * much time is left before the screen closes (0-100; -1: it stays). */
    int depth;
    unsigned holdMs;
    bool holdWarn;
    int countdown;
    char toast[kTextMax + 1];
    char hint[kTextMax + 1];
    bool confirmCard;
    bool resultLaunch;
    bool successArt;
    // Compact visual snapshot for Status and GamepadTest custom cards.
    bool padConnected;
    int8_t padLx, padLy, padRx, padRy;
    uint8_t padLt, padRt;
    uint16_t padButtons;
    uint8_t padFamily;
    bool statusOk[4];
    char statusVersion[24];
    int theme;            // a model::Theme: the palette (theme.hpp)
    int phoneLink;        // a PhoneLink
    bool appViewSelector; // last two logical items: Settings and the view selector
    bool appGrid;
    bool appPicked;
    size_t appTiles;
    unsigned char appIcons[kAppsMax]; // zero is the letter fallback
    unsigned iconsSerial;             // appIconsSerial(): a picture that came after its entry
    bool appActive[kAppsMax];
    char appControls[kTextMax + 1]; // right of a focused app's status
    unsigned appNameTick;           // only advances when the focused label overflows
    /* How far what moves by itself is (the cursor on its way, a bar filling, a
     * dialog rising, a busy title's dots): the renderer's digest, so that a
     * view on its way differs from the one shown (UiRenderer::prepare). */
    unsigned motion;
    /* The install screen's panel (install_draw.cpp). Without a version the
     * package is not known yet (it still arrives): `installName` says what
     * goes on and a parcel takes the icon's place. */
    bool installCard;
    unsigned char installIcon;
    char installName[65];
    char installVersion[kTextMax + 1];
    unsigned installSteps[4], installCount, installIndex;
    Modal modal;

    bool valid() const;
    void setErrorMessage(const char *message);
    void setLoadingMessage(const char *message);
    bool operator==(const UiView &other) const;
    bool operator!=(const UiView &other) const {
        return !(*this == other);
    }
};

} // namespace gui
} // namespace nbt

#endif
