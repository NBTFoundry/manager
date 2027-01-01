// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_UI_CONTROLLER_HPP
#define NBT_GUI_UI_CONTROLLER_HPP

#include "nbt/core/secure.hpp"
#include "nbt/core/span.hpp"
#include "nbt/core/status.hpp"
#include "nbt/display/wal.hpp"
#include "nbt/gui/app_menu.hpp"
#include "nbt/gui/files_state.hpp"
#include "nbt/gui/restart_ui.hpp"
#include "nbt/gui/selftest_ui.hpp"
#include "nbt/gui/status_page.hpp"
#include "nbt/gui/text.hpp"
#include "nbt/gui/ui_view.hpp"
#include "nbt/gui/wifi_code.hpp"
#include "nbt/process.h"
#include "nbt/settings.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace nbt {
namespace gui {

static const size_t kReplyMax = 4096;
static const size_t kCommandMax = 192; // SHORTCUTS SET with three 48-character ids
static const unsigned kPollMs = 1000;
// For the worker's answer: one that waits for a slow disk is not one that hangs.
static const unsigned kReplyMs = 15000;
static const unsigned kDeferMs = 3000;       // a press kept while a poll is answered
static const unsigned kProgressPollMs = 500; // the install screen's bars
static const unsigned kPairingMs = 60000;
static const unsigned kHoldMs = 1500;
static const unsigned kHoldShowMs = 500;
static const unsigned kHoldLineMs = 150;   // a held push shows on its tile from then on
static const unsigned kLaunchShowMs = 250; // a start from the list shows its wait from then on
static const unsigned kPairingUsbMs = 300000;
static const unsigned kResultCloseMs = 8000; // an install's result closes by itself
static const unsigned kToastMs = 2600;
static const unsigned kStaleListMs = 5000; // LIST again for an unlisted application
static const size_t kVersionMax = 23;
static const size_t kShortcutEntries = 3; // iDrive's App shortcut entries (NBT_SHORTCUTS)

/* Worker STATUS state numbers; see PROTOCOL.md. */
enum WorkerStateCode {
    W_IDLE,
    W_SESSION,
    W_VERIFIED,
    W_INSTALLING,
    W_INSTALLED,
    W_FAILED,
    W_OPENED,
    W_RECEIVING // a package arriving from a paired phone, before its session
};

enum RequestKind {
    R_NONE,
    R_LIST,
    R_RUNNING,
    R_SESSION,
    R_STATUS,
    R_START,
    R_STOP,
    R_APPROVE,
    R_CANCEL,
    R_SETTINGS,
    R_SET,
    R_REMOVE,
    R_UNBLOCK,
    R_SERVICES,
    R_PROGRESS, // PROGRESS: the install screen's step and its percentage
    R_BATCH,    // BATCH: a phone's "Update all" batch, listed on its review
    R_HIDDEN,   // HIDDEN: after a full LIST, how many applications it left out
    R_PHONE_STATUS,
    R_PHONE_OPEN,
    R_PHONE_USB_OFF,
    R_PHONE_YES,
    R_PHONE_NO,
    R_PHONES,
    R_PHONE_FORGET,
    R_SETUP,       // after R_PHONE_*: replies go through phoneReply, then setupReply
    R_SETUP_NAMES, // SETUP NAMES: the App shortcut names, right before a restart
    R_IDRIVE_RESTART,
    R_SSH_ENABLE, // SSH ENABLE: toolsReply starts sshd, telnetd and qconn until a restart
    R_LANGUAGE,   // SET manager language: languageReply, after setupReply
    R_AUTOSTART,  // AUTOSTART <app> on|off: autostartReply (autostart_ui.hpp), after setupReply
    R_SHORTCUT,   // SHORTCUTS SET: shortcutReply (shortcut_ui.hpp), after setupReply
    R_SHORTCUTS,  // SHORTCUTS: the three entries' applications
    R_SELFTEST_PREPARE, // SELFTEST ...: selfTestReply (selftest_ui.hpp), after setupReply
    R_SELFTEST_REPORT,
    R_SELFTEST_LAST,
    R_FILES, // FILES: filesReply (files_ui.hpp), after setupReply
    R_FILES_DELETE,
    R_FILES_SCAN,
    R_FILES_USB,
    R_FILES_IMPORT
};

/* The manager's Settings list: its declared settings, then these. */
enum ManagerEntry {
    EntryLanguage,
    EntryPair,
    EntryPhones,
    EntryStatus,
    EntrySelfTest, // Self test (selftest_ui.hpp)
    EntryTools,    // the Tools menu (tools_ui.hpp): restart the head unit, enable SSH
    kManagerEntries
};

class WorkerChannel;

struct WorkerStatus {
    int state;
    char app[kIdMax + 1];
    char installed[kIdMax + 1];
    char proposed[kIdMax + 1];
    uint64_t sequence;
    char digest[65];
    char message[128];
    char developer[33];                   // the developer key's name; empty for the apps key
    unsigned permissions, newPermissions; // NBT_PERM_*, and those an update adds
    unsigned runIndex, runTotal;          // its place in a phone's update run; 0 outside one
    // A phone's "Update all" batch (PROTOCOL.md "Update batches"): at its review
    // `batch:<count>`, at its end `batch:<count>:<installed>` (batchDone).
    unsigned batchTotal, batchInstalled;
    bool batchDone;
    // While its packages arrive, `recv:<received>:<count>`: those in, the one
    // being checked counted, of all it announced (0 of 0 outside one).
    unsigned recvDone, recvTotal;
};

/* A batch's packages as BATCH lists them, for its review. */
struct BatchItem {
    char app[kIdMax + 1];
    char installed[kIdMax + 1];
    char version[kIdMax + 1];
    unsigned permissions, newPermissions;
    char developer[33];
    bool kept; // listed for the install; else left out, `reason` says why
    char reason[41];
};
struct BatchList {
    unsigned count;
    BatchItem items[16];
};

struct Request {
    char command[kCommandMax];
    unsigned timeoutMs;
};

class UiController {
public:
    UiController();
    ~UiController();
    UiController(const UiController &) = delete;
    UiController &operator=(const UiController &) = delete;

    core::Status init(const char *interfaceName, unsigned port);
    int press(Key key);
    int release(Key key);
    int readInputFd(int fd, bool apply);
    void setVersion(const char *version);
    int nextRequest(uint64_t nowMs, Request &request);
    /* The worker command for request `kind` (ui_commands.cpp): 0, else -1. */
    int formatCommand(int kind, char *command, size_t size);
    /* 0: taken. 1: not understood, but to a request the GUI sends by itself (LIST, RUNNING,
     * STATUS, PROGRESS, PHONE STATUS, SETUP, FILES USB): the worker answered, so it stays and
     * the next one is asked. -1: a protocol error on the driver's own request, fatal. */
    int reply(const char *reply, uint64_t nowMs);
    int protocolError(int kind);
    void requestFailed();
    /* Takes the worker's reply when it is there, else submits the next request. */
    void pump(WorkerChannel &channel);
    core::Status view(UiView &view) const;
    core::Status pairingLink(core::Span<char> output) const;
    bool wantsExit() const {
        return exitRequested != 0;
    }
    /* A manager update was approved and its moment to start has come. */
    bool managerRestartDue(uint64_t nowMs) const {
        return restart.dueMs && nowMs >= restart.dueMs;
    }
    /* True once after START answered "OK screen": `target` is to have the panel. */
    bool takeHandover() {
        const bool requested = handover != 0;
        handover = 0;
        appRun = requested ? 1 : appRun; // its wait stays until its picture shows (startShown)
        return requested;
    }
    /* True once when the application handed the panel was seen running in
     * RUNNING and then no longer is. */
    bool takeAppEnded() {
        const bool ended = appRun == 3;
        appRun = ended ? 0 : appRun;
        return ended;
    }
    void handoverFailed();
    /* Aborts a running or failed screen application: returns to Apps and stops
     * `target`, saying `why` ({1}: the application). */
    void abortApp(TextId why);
    /* Logs screen changes without credentials or request bodies. */
    void logChanges();
    void setNotice(const char *notice);
    /* HIDDEN's answer: more installed than the list shows, said once (hidden_apps.cpp). */
    void hiddenReply(const char *replyText);
    void showToast(const char *msg);
    bool resultCanLaunch() const;
    void resetTransientState();
    void noteSettingSaved();
    int home();
    bool installing() const;
    /* An install or update under way, from the session to the installation:
     * the GUI does not close for idling meanwhile. */
    bool updating() const {
        return installing() || screen == Pairing || screen == Waiting || screen == PhoneConfirm ||
               screen == Review || (screen == UsbFiles && files.usbPhase == UsbImporting);
    }
    static int parseStatus(const char *reply, WorkerStatus &status);
    /* The car's Wi-Fi Direct group from SESSION; only Pair a phone shows its Wi-Fi QR. */
    bool setWifi(const char *ssid, const char *pass) {
        if (!wifiSsidValid(ssid) || !wifiPassValid(pass) || !wifiPass.set(pass)) {
            return false;
        }
        memcpy(wifiSsid, ssid, strlen(ssid) + 1);
        return true;
    }
    /* A phone's "Update all" batch under review or installing (PROTOCOL.md
     * "Update batches"): its review lists the packages, one Install for all. */
    bool inBatch() const {
        return review.batchTotal && !review.batchDone;
    }
    /* The batch review's package rows, before its Cancel and Install all. */
    size_t batchRows() const {
        size_t n = 0;
        for (unsigned i = 0; i < batch.count; ++i) {
            n += batch.items[i].kept;
        }
        return n;
    }
    bool hasWifi() const {
        return wifiSsid[0] != 0;
    }
    void clearSecrets();

    void go(Screen nextScreen);
    void mainMenu(size_t index);
    bool managerSettings() const;
    size_t managerEntry(ManagerEntry entry) const {
        return settings.count + static_cast<size_t>(entry);
    }
    /* Shows the language the setting and iDrive ask for (nbt/model/language.hpp). */
    void applyLanguage();
    size_t appIndex(const char *name) const;
    /* An application's page: its declared settings, Start with the car
     * (autostart_ui.hpp), then Stop while it runs, Unblock, Files, Uninstall.
     * Its App shortcut is set in Settings > App shortcuts (shortcut_ui.hpp). */
    size_t autostartItem() const {
        return settings.count;
    }
    size_t stopItem() const {
        return settings.count + (managerSettings() ? 0u : 1u);
    }
    bool stopEntry() const;
    bool unblockEntry() const {
        return !managerSettings() && !strcmp(settingsApp, quarantinedApp);
    }
    size_t unblockItem() const {
        return stopItem() + (stopEntry() ? 1u : 0u);
    }
    /* The Settings item for settingsApp's files (capability `files`), then the
     * one that uninstalls it (neither offered for the manager). */
    bool filesEntry() const {
        return !managerSettings() && files.offered;
    }
    size_t filesItem() const {
        return unblockItem() + (unblockEntry() ? 1u : 0u);
    }
    size_t uninstallItem() const {
        return filesItem() + (filesEntry() ? 1u : 0u);
    }
    void leaveSettings();
    void leaveSession(const char *msg);
    void showResult(const char *msg, const char *detailText, int resultKind = 0);
    void fail(int isFatal, const char *msg);
    size_t itemCount() const;
    bool inputBusy() const;
    bool pollBusy() const;
    void replayDeferred(uint64_t nowMs);

    Screen screen;
    char interfaceName[16];
    unsigned port;
    char version[kVersionMax + 1];
    char apps[kAppsMax][kIdMax + 1];
    size_t appCount;
    AppMenu appMenu;
    char appStatus[kAppsMax][kAppStatusMax + 1];
    unsigned char running[kAppsMax];
    unsigned char service[kAppsMax] = {}; // only its service runs (SERVICES)
    // Application `i` or its service runs: holding the push stops them.
    bool runs(size_t i) const {
        return i < appCount && (running[i] || service[i]);
    }
    unsigned char needsUpdate[kAppsMax] = {}; // disabled until updated (LIST "<app>|update")
    char app[kIdMax + 1];
    char target[kIdMax + 1];
    int stopping;
    char settingsApp[kIdMax + 1];
    int liveSettings;
    nbt_settings settings;
    size_t settingIndex;
    char settingValue[NBT_SETTING_CHOICE_MAX + 1];
    int holding;
    Key holdKey = KeySelect;
    size_t holdIndex;
    uint64_t holdMs;
    int holdFired;
    uint64_t clockMs;
    size_t focus;
    WorkerStatus status;
    WorkerStatus review;
    /* What the package still arriving says it is (its manifest, not checked
     * yet): the install screen names it until its review. No application
     * until that much is in. */
    WorkerStatus arriving;
    char host[32];
    char message[kTextMax + 1];
    char detail[2 * kTextMax + 2]; // the worker's reason, shown on up to two lines
    char notice[kTextMax + 1];
    bool hiddenDue = false;  // the last LIST was full: more may be installed
    unsigned appsHidden = 0; // as last told in the notice
    char toastText[kTextMax + 1] = {};
    uint64_t toastUntilMs = 0;
    bool themeDirty = false;
    bool resetOrderConfirm = false;
    size_t resetOrderFocus = 0;
    char captureNote[kTextMax + 1];      // CaptureWatch: when iDrive gets the keys too
    char captureSeen[kTextMax + 1] = {}; // the capture note last closed on the main menu
    int queued;
    int outstanding;
    /* A press that came while only a poll was under way (a STATUS on the
     * install question, each second): pressed again once it is answered, if
     * the screen is still the one pressed (kDeferMs at most). */
    unsigned viewSerial = 0; // counts go()
    bool deferred = false;
    Key deferredKey = KeySelect;
    Screen deferredScreen = Loading;
    size_t deferredFocus = 0;
    unsigned deferredSerial = 0;
    uint64_t deferredMs = 0;
    int fatal;
    unsigned unreadReplies = 0; // replies not understood since the last one that was
    int exitRequested;
    int handover;
    int appRun = 0;             // the handed-over application: 1 started, 2 seen running, 3 ended
    bool targetRunning = false; // the last RUNNING listed `target`
    // The last RUNNING named an application the last LIST did not have (installed
    // since): not a protocol error, the list is read again (crash-intake #36).
    bool listStale = false;
    uint64_t listReloadMs = 0;   // ...not again before
    bool startAfterList = false; // Open on an install's result: LIST, then START `target`
    // This application starts, from the list or by an App shortcut the manager
    // opened for: its icon, "Starting <app>..." and a spinner instead of the
    // list, until it starts (shortcut_ui.hpp).
    char launching[kIdMax + 1] = {};
    uint64_t launchSinceMs = 0; // ...shown since
    uint64_t launchMs = 0;      // ...the clock its spinner turns with
    // The application START last answered a plain OK for: one that holds iDrive
    // itself is handed the panel once its hold begins (gui_panel.cpp).
    char holdTarget[kIdMax + 1] = {};
    // The install screen (PROTOCOL.md "Install progress"): a package being
    // received, then the worker's step (NBT_STEP_*) and its percentage.
    bool receiving = false;
    unsigned recvSeen = 0; // a batch's packages in, when last seen: the next one's bar from 0
    unsigned installStep = 0;
    unsigned stepPercent = 0;
    RestartState restart = RestartState(); // the manager or the head unit restarting
    bool managerPlacing = false; // GuiSession: the manager's surface not back on the panel yet
    uint64_t nextPollMs;
    uint64_t pairingDeadlineMs;
    unsigned pairingLeftS;
    int connected;
    Screen loggedScreen;
    int loggedConnected;
    char wifiSsid[33];
    char phoneAction[33] = {};
    bool phoneBusy = false; // a phone's transfer or archive under way: no closing for idling
#if NBT_WAL_DISPLAY
    // readInputFd() read a BACK or a MENU it did not apply; the session clears them
    bool ignoredBack = false, ignoredMenu = false;
#endif
    char phoneName[33] = {};
    char phoneCode[7] = {};
    char phoneApp[49] = {};
    bool phonePair = false;
    bool phoneUsb = false;
    int phoneLink = PhoneLinkUnknown; // from PHONE STATUS's last field
    // A developer key the phone asks to add ('k') or remove ('u'), shown on
    // PhoneConfirm with its name and fingerprint; 0 for pairing.
    char phoneKey = 0;
    char keyName[33] = {};
    char keyPrint[20] = {};
    char phoneIds[4][65] = {};
    char phoneNames[4][33] = {};
    size_t phoneCount = 0;
    size_t phoneSelected = 0;
    int pairRequested = 0;  // Settings > Pair a phone: open the Wi-Fi code once the session is up
    int setupDue = 1;       // SETUP once the list shows; again while an update is on trial
    uint64_t setupAtMs = 0; // not before
    uint64_t trialSinceMs = 0; // this manager runs on trial since (SETUP "trial"), 0: not
    int restartFromTools = 0;  // the restart confirmation came from Tools (tools_ui.hpp)
    int renameDue = 0;     // an App shortcut changed: on the list, asked to restart (setup_ui.hpp)
    int restartRename = 0; // the restart question applies the App shortcut names first
    int restartFromShortcuts = 0; // ...asked on leaving App shortcuts: Later goes back there
    int settingsSection = 0;      // the manager's Settings section shown (settings_sections.hpp)
    char shortcutApps[kShortcutEntries][kIdMax + 1] = {}; // App shortcuts, as SHORTCUTS read
    char shortcutNext[kShortcutEntries][kIdMax + 1] = {}; // ...as SHORTCUTS SET writes them
    size_t shortcutSlot = 0;                              // the entry whose page shows (0-based)
    int shortcutsChanged = 0;   // written during this visit: leaving asks to restart
    uint64_t resultSinceMs = 0; // the Result screen shows since, and a key said to keep it
    int resultStay = 0;         // (screen_motion.hpp)
    int resultPolled = 0;       // the status asked for on a result only looks for a package
    // What the Result screen is about: a Tools request (its kind), a pairing that could not
    // open (R_SESSION: Add Phone's title, OK goes back there), else 0, an install or update.
    int resultKind = 0;
    // An installation produced this Result (status_update.cpp, a batch's end): it closes by
    // itself, offers Open and draws the install's card. Never read from `status`, which
    // stays Installed long after (an error shown later closed by itself, 0.44.0 on).
    bool resultInstalled = false;
    int faultStop = 0;
    char quarantinedApp[kIdMax + 1] = {};
    char stopNote[kTextMax + 1] = {};          // "Stopping <app>" while that is the message shown
    int languageChoice = model::kLanguageAuto; // manager/language, as loaded or saved
    int carLanguage = -1;                      // iDrive's language as a model::Language; -1 unknown
    int languagePick = -1;                     // the choice being saved (R_LANGUAGE)
    int autostart = 0;       // settingsApp starts with the car (SETTINGS <app> live)
    int autostartPaused = 0; // ...but is paused after failed automatic starts
    int autostartPick = 0;   // the choice being saved (R_AUTOSTART)
    int shortcut = 0;        // settingsApp's App shortcut entry, 0 none (+shortcut<n>)
    int shortcutPick = 0;    // the entry being saved (R_SHORTCUT)
    int settingsUpdate = 0;  // settingsApp is disabled until updated (SETTINGS "+update")
    char settingsVersion[kIdMax + 1] = {}; // its installed version ("+version:")
    BatchList batch = BatchList();         // a batch's review list (R_BATCH); count 0 until read
    StatusFacts facts;                     // Settings > Status and the gamepad test (gatherStatus)
    // An application's files (files_ui.hpp). Not "= {}": GCC 4.8 (QNX) flags that
    // with missing-field-initializers.
    FilesState files = FilesState();
    SelfTestState selfTest = SelfTestState(); // Settings > Self test (selftest_ui.hpp)

private:
    core::SecureString<63> wifiPass;
};

} // namespace gui
} // namespace nbt

#endif
