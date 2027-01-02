// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_HMI_HOLD_HPP
#define NBT_GUI_HMI_HOLD_HPP

#include "nbt/bridge_hold.h"
#include "nbt/gui/phone_show.hpp"
#include "nbt/time_limits.h"

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

namespace nbt {
namespace gui {

static const char kHoldSignalPath[] = "/dev/shmem/nbt-manager-hmi";
static const char kHoldLivenessPath[] = "/dev/shmem/nbt-manager-gui-live";
static const unsigned kHoldPollMs = 250;
static const unsigned kHoldStartMs = NBT_HOLD_START_MS;
static const unsigned kHoldLivenessMs = NBT_HOLD_LIVENESS_MS;
static const unsigned kHoldTries = 4;

enum HoldPhase { HoldIdle, HoldStarting, HoldOpen, HoldSteppedAside };

enum HoldState { HoldBlank, HoldParent };

/* SignalFront: the phone asks for the manager while its GUI runs; one that
 * handed the panel to an application takes it back (the application paused)
 * and returns it when the driver closes the manager. */
enum HoldSignal { SignalAside = 1, SignalShow = 2, SignalFront = 3, SignalPause = 4 };

enum HoldReadResult { HoldReadError = -1, HoldReadOk = 0, HoldReadAbsent = 1 };

enum HoldAction {
    HoldSpawn = 1u,
    HoldFocus = 2u,
    HoldRelease = 4u,
    HoldAside = 8u,
    HoldShow = 16u,
    HoldPoll = 32u,
    HoldToParent = 64u, // put iDrive on the parent state 15 first
    // Back to the list holding the entry (event 51), then the parent (52): a
    // fresh start of the move, when iDrive ignored the parent event.
    HoldReopen = 128u,
    HoldPause = 256u,
    // The plugin's own popup, for iDrive to take the parent event (own_popup.hpp).
    HoldPopup = 512u
};

enum HoldInterruption { HoldYield, HoldWait, HoldRecover };

class HmiHold {
public:
    HmiHold();
    void reset() {
        *this = HmiHold();
    }
    /* The entry selected, or `fromPhone`: opened for a paired phone (its wake
     * request), from whatever screen iDrive shows. */
    unsigned entry(uint64_t nowMs, bool running, bool fromPhone = false);
    void focus(HoldState state, bool focused, uint64_t nowMs);
    unsigned poll(uint64_t nowMs, bool running, HoldInterruption interruption = HoldYield);
    /* Its popup was raised and iDrive is on neither of its states yet. */
    bool seeking() const {
        return popupAsked && (phase == HoldStarting || phase == HoldOpen) && !blank && !parent;
    }

    bool inUse() const {
        return phase != HoldIdle;
    }
    /* The manager's window is on the panel. */
    bool onPanel() const {
        return phase == HoldOpen && shown;
    }

    HoldPhase phase;
    uint64_t startedMs;
    uint64_t focusMs;
    uint64_t leftMs;
    uint64_t parentMs;
    unsigned tries;
    bool blank;
    bool parent;
    bool seen;
    bool shown; // HoldShow sent since the entry, which may be over: onPanel()
    // Opened for the phone: no event of the hold's own unless iDrive is on the
    // parent or the blank state already (an application of ours held it); the
    // window covers iDrive without a hold (phone_show.hpp).
    bool phone;
    // The entry's focus events all went unanswered while the GUI runs (car,
    // 0.35.2: after a USB phone left, iDrive moved to neither state): the
    // window covers iDrive's screen without a hold, as for a phone.
    bool unanswered;
    // The caller's, at each poll: the plugin's popup may be raised (IdriveScreen::popup).
    bool mayPopup;
    bool popupAsked; // once an entry
};

/* An application's focus hold (capability `hold`, bridge 1.6): its host relays
 * the application's request in kAppHoldRelayPath; the plugin answers in
 * <kAppHoldAnswerDir>/nbt-bridge1-<app>.hmi (include/nbt/bridge_hold.h). */
static const char kAppHoldRelayPath[] = "/dev/shmem/nbt-bridge1-hmi";
static const char kAppHoldAnswerDir[] = "/dev/shmem";

/* An application's picture is on the panel from its request on (its host composes
 * it), so its input does not wait for iDrive longer than its usual answer takes
 * (some 0.3 s in the car). */
static const unsigned kAppInputMs = 500;

enum AppAnswer { AnswerNone = 0, AnswerHeld = 1, AnswerAside = 2 };

struct AppRequest {
    uint64_t sequence;
    char app[NBT_HOLD_APP_MAX + 1];
    nbt_hold_word word;
};

/* iDrive's screen, for an application whose hold iDrive never answered: `safe`,
 * the car needs it for nothing (no reverse gear, park assist, camera view or
 * call); `context`, the visible one, -1 unknown; `keyMs`, when a key that
 * chooses a screen of iDrive's (MENU, a mode key, a number key) last reached
 * iDrive, 0 never; `popup`, the plugin's own popup may go over that screen:
 * known, `safe` and not the welcome screen, which stays on top of it; `view`, it is
 * the view behind the car that is needed, at once. */
struct IdriveScreen {
    IdriveScreen(bool isSafe, int visible, uint64_t chosenMs, bool mayPopup = false,
                 bool needsView = false)
        : safe(isSafe), context(visible), keyMs(chosenMs), popup(mayPopup), view(needsView) {
    }

    bool safe;
    int context;
    uint64_t keyMs;
    bool popup;
    bool view;
};

/* The decisions, host-testable: poll() is given the relay's request when it is
 * fresh (else NULL) and whether the manager's own hold is in use, which has
 * priority. It returns HoldAction bits for the focus events and says what to
 * tell which application. `hold` takes iDrive to the blank state as the
 * entry does and keeps it there after BACK; `peek` keeps it without
 * re-asserting it (iDrive's favourites preview); iDrive leaving for its own
 * screen, the manager or another application taking the hold, answer `aside`,
 * after which only a new request (a new sequence) holds again.
 *
 * iDrive may answer none of the hold's focus events: back in the car, its
 * welcome screen or another popup of its own is on top (car, 0.60.0: Android
 * Auto drew its picture and got no key and no touch until it was closed). The
 * plugin's own popup, raised first, gets the hold past most of those
 * (own_popup.hpp). Its input does not wait for that: without an answer for
 * kAppInputMs the application is told `held` all the same, over iDrive's screen
 * as the manager's own window (phone_show.hpp): its keys and touches come, the
 * plugin keeps the knob from iDrive (overIdrive()). iDrive is asked on, its late
 * answer makes the hold the usual one, and the screens it passes until the last
 * try are the hold's own doing. After that iDrive's screen changing, and at any
 * time a key that chooses one, or the car needing it, answer `aside`.
 *
 * An application that asks as reverse is engaged, or while it is, has its picture
 * over the camera and no answer from iDrive: `aside` after kAppInputMs, at once
 * when it waits for the manager. */
class AppHold {
public:
    AppHold();
    void reset();
    unsigned poll(uint64_t nowMs, const AppRequest *request, bool manager,
                  char answerApp[NBT_HOLD_APP_MAX + 1], AppAnswer &answer,
                  const IdriveScreen *screen = NULL);
    void focus(HoldState state, bool focused, uint64_t nowMs);
    bool active() const {
        return active_;
    }
    const char *app() const {
        return app_;
    }
    /* Told `held` without iDrive's answer: iDrive's own screen is under the
     * application, and would follow the knob. */
    bool overIdrive() const {
        return active_ && over_.on;
    }
    /* The same after the last try: iDrive is asked for nothing any more. Only then
     * may it be sent off its welcome screen: its menu, coming up in the middle of a
     * slow handover, takes the screen back (simulator, 30 Dec 2026). */
    bool refused() const {
        return overIdrive() && hold_.unanswered;
    }
    /* iDrive has not returned from a focus event (plugin/focus_events.hpp). An
     * application over its screen needs nothing from it: it keeps its input, and
     * iDrive is asked anew. False: held by iDrive or not at all, the hold is lost. */
    bool stalled(uint64_t nowMs);
    bool seeking() const {
        return active_ && hold_.seeking();
    }
    /* iDrive is on one of the plugin's states for the application. */
    bool reached() const {
        return active_ && (hold_.blank || hold_.parent);
    }
    /* The last poll told app() aside because iDrive took the screen. */
    bool idriveTook() const {
        return idriveTook_;
    }
    /* `app`, told aside, is held again on its current request
     * (gui::AppReturn), as on a new one. */
    void readmit(const char *app);

private:
    unsigned stepAside(char answerApp[NBT_HOLD_APP_MAX + 1], AppAnswer &answer);

    HmiHold hold_;
    PhoneShow over_;
    char app_[NBT_HOLD_APP_MAX + 1];
    uint64_t sequence_;
    uint64_t askedMs_; // when this hold began
    bool active_;
    bool idriveTook_;
    bool asideKnown_;
    uint64_t asideSequence_;
    char asideApp_[NBT_HOLD_APP_MAX + 1];
};

/* BACK while an application holds iDrive (nbt/capture/back.h): the capture
 * shim keeps it from iDrive. An application that lets go with BACK down, or
 * up for at most kBackLeaveMs (its own way out: Android Auto's BACK hold),
 * hands iDrive's place to the manager, which opens once BACK is up (at most
 * kBackWaitMs later), so that neither iDrive nor the manager takes the press.
 * Zero-initialized; poll() at each of the plugin's polls. */
static const unsigned kBackLeaveMs = 2500;
static const unsigned kBackWaitMs = 5000;

struct HeldBack {
    /* Nothing: as before; Wait: iDrive stays held (no release), poll again
     * soon; Open: the manager opens in the application's place. */
    enum Step { Nothing, Wait, Open };
    /* `released`: the application let go at this poll; `back`: the shim's
     * answer (1 down, 0 up, -1 none) and `upMs` the release it gave. */
    Step poll(uint64_t nowMs, bool released, int back, uint64_t upMs);

    uint64_t leaveMs; // the application let go on BACK, the manager not yet open
};

/* The relay's request, when its line parses and is at most NBT_HOLD_FRESH_MS
 * old by nowMs (the hosts and the plugin share the monotonic clock). */
const char *appHoldRelayPath(); // kAppHoldRelayPath, or a test's
bool appHoldRelayRead(const char *path, uint64_t nowMs, AppRequest &out);
int appHoldRelayWrite(const char *path, uint64_t nowMs, uint64_t sequence, const char *app,
                      nbt_hold_word word);
/* <dir>/nbt-bridge1-<app>.hmi, `<sequence> held|aside`. */
int appHoldAnswerPath(const char *dir, const char *app, char *out, size_t size);
int appHoldAnswerWrite(const char *dir, const char *app, uint64_t sequence, AppAnswer answer);

/* A line in /dev/shmem, rewritten in place with one write and cut to its
 * length; read whole. Private regular files of this user only. */
int shmemWriteLine(const char *path, const char *text, size_t length);
/* Bytes read (at most `size`), or -1. */
int shmemReadLine(const char *path, char *out, size_t size);

int holdSignalParse(const char *text, size_t size, uint64_t &sequence, HoldSignal &signal);
HoldReadResult holdSignalRead(const char *path, uint64_t &sequence, HoldSignal &signal);
int holdSignalWrite(const char *path, uint64_t sequence, HoldSignal signal);
int holdLivenessWrite(const char *path, pid_t pid, uint64_t nowMs);
/* A fresh line of a process that runs; `writer`, when given, receives its pid. */
bool holdLivenessRead(const char *path, uint64_t nowMs, pid_t *writer = NULL);

} // namespace gui
} // namespace nbt

#endif
