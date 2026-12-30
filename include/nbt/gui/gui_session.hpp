// SPDX-License-Identifier: MPL-2.0
/* Interactive manager GUI session and event loop; a client of the worker. */
#ifndef NBT_GUI_GUI_SESSION_HPP
#define NBT_GUI_GUI_SESSION_HPP

#include "nbt/ccs.h"
#include "nbt/display/placement.hpp"
#include "nbt/gui/capture_link.hpp"
#include "nbt/gui/capture_watch.hpp"
#include "nbt/gui/frame_pacer.hpp"
#include "nbt/gui/gamepad_input.hpp"
#include "nbt/gui/language_watch.hpp"
#include "nbt/gui/plugin_link.hpp"
#include "nbt/gui/screen_window.hpp"
#include "nbt/gui/theme.hpp"
#include "nbt/gui/touch_input.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/volume_osd.hpp"
#include "nbt/gui/worker_channel.hpp"
#include "nbt/gui/worker_client.hpp"

#include <signal.h>
#include <stdint.h>

namespace nbt {
namespace gui {

static const uint64_t kIdleMs = 120000u; // the shown manager closes after this without input

struct GuiSessionConfig {
    const char *root;
    const char *version;
    const char *interfaceName;
    unsigned port;
    int slot;
    int readyFd;
    int workerFd; // the launcher's worker channel (--worker-fd)
    const char *testWorker;
    const char *signalPath;
    const char *livenessPath;
    const char *capturePath;
    const char *diagPath; // the capture shim's ring (CaptureWatch); NULL: not watched
    bool recovered;
    const char *languagePath; // iDrive's language from the plugin (car_language.hpp); NULL: none
    const char *makePath;     // the car's CarPlay configuration (model/theme.hpp); NULL: none
    bool handover;            // started right after a GUI that ended for a manager update
};

class GuiSession {
public:
    GuiSession();
    ~GuiSession();

    int init(const GuiSessionConfig &config);
    void setCaptureController(const nbt_ccs_config &ccs) {
        capture_.setController(ccs);
    }
    void setNotice(const char *notice) {
        ui_.setNotice(notice);
    }
    /* 0 when started; 1 when LayerManager gave no panel (end, no restart); -1 on failure. */
    int start(bool &workerStarted);
    int run(int inputFd, const volatile sig_atomic_t &stopping);
    void closeSession();
    const char *exitReason() const {
        return exitReason_;
    }
    /* The step a status-1 exit failed at (`start.worker`, `run.frame`,
     * `main.lock`, ...): closeSession() writes `closing.done (<step>)` as the
     * last stage, which a crash report keeps. The first one counts. A GUI
     * told to stop names the step the signal found it in instead (guiStoppedIn()). */
    void noteFailure(const char *step);
    /* The GUI ended for an approved manager update (NBT_MANAGER_GUI_EXIT_UPDATE). */
    bool updating() const {
        return updating_;
    }
    /* Gives the liveness line to the launcher, which keeps iDrive held until
     * the new release's GUI runs (src/launcher/update_handover.cpp). */
    void handLivenessToLauncher();

private:
    GuiSession(const GuiSession &);
    GuiSession &operator=(const GuiSession &);

    int drawUi(const UiView &view);
    /* drawUi at most once per frame (30 fps), timing slow frames. */
    int drawFrame(const UiView &view);
    core::Status startWorker();
    int pollHoldSignal(bool &shouldExit);
    int front();
    /* The driver closed the manager; false when it goes back to the
     * application the phone brought it in front of (front()). */
    bool wantsExit();
    int showManager();
    int firstFrame();
    bool startShown() const;
    int showHandedOver();
    bool endForUpdate();
    /* Route touch to the visible app (dropped for one that takes none), or
     * interpret it on the manager's own screen (gui_touch.cpp): taps choose an
     * item, drags move the focus, a swipe to the right is BACK. */
    enum TouchOwner { TouchIdrive, TouchManager, TouchApp, TouchKept };
    void serviceTouch();
    void endTouch();
    void endAppTouch();
    void beginAppTouch();
    void setTouchOwner(TouchOwner owner);
    void forwardTouch(const TouchSample &sample);
    void connectAppTouch();
    void applyTouch(const TouchGesture &gesture);
    void handOver();
    /* The application the driver chose holds iDrive itself (`hold`, `panel`):
     * the manager closes for it once its hold begins (gui_panel.cpp). */
    void serviceHeldApp(bool &shouldExit);
    /* iDrive took the screen from the application shown: its host pauses it
     * (nbt/process/app_pause.hpp). */
    /* `toReturn`: iDrive took the screen; the plugin brings it back
     * (nbt/gui/app_return.hpp). False when the application has ended.
     * `paused`, when given, says whether its host was told to pause it. */
    bool pauseShownApp(bool toReturn = false, bool *paused = nullptr);
    void pauseStartingApp(); // the GUI closes while it starts one
    void leaveAppOnMenu();   // iDrive did not take the screen for a MENU
    /* A short iDrive display (nbt/gui/brief_aside.hpp): the paused application
     * is kept for a resume; resumeKept() shows it again through the worker. */
    void keep();
    int resumeKept();
    void resumeAnswered();
    void keptTooLong(bool &shouldExit);
    int servicePanel(bool &shouldExit);
    int stepWorkerAndUi();
    int sendReadyHeartbeat();
    void setStage(const char *stage);
    void refreshShutdownHeartbeat();
    int finishRun(int result);
    /* noteFailure(step), then finishRun(1). */
    int failRun(const char *step);
    /* Both heartbeats while a LayerManagerControl call blocks the loop. */
    static void beatWhileWaiting(void *session);
    int waitInput();

    GuiSessionConfig config_;
    WorkerClient client_;
    WorkerChannel channel_; // client_'s requests, on their own thread once started
    UiController ui_;
    UiView view_;
    UiView shown_;
    ScreenWindow screen_;
    VolumeOsd volumeOsd_;
    display::Placement panel_; // the manager's surface or the application's
    PluginLink plugin_;
    CaptureLink capture_;
    CaptureWatch captureWatch_;
    GamepadInput gamepad_;
    LanguageWatch language_;
    ThemeWatch theme_;
    TouchSocket touchSocket_;
    core::UniqueFd touchApp_;
    char touchTarget_[64];    // the application handed the panel, "" when none
    uint64_t touchConnectMs_; // when its touch channel is tried next
    uint64_t menuMs_ = 0;     // a MENU over an application, iDrive's answer awaited
    uint64_t touchSinceMs_;   // when the panel was handed to it
    uint32_t touchSequence_;
    bool touchResetPending_;
    TouchOwner touchOwner_ = TouchIdrive;
    TouchFrames touchFrames_;
    TouchTracker touchTracker_;
    uint64_t nowMs_;
    uint64_t deadlineMs_;
    uint64_t heartbeatMs_;
    uint64_t backHoldMs_;
    FramePacer pacer_; // 30 fps
    int inputFd_;
    bool hidden_; // the manager's own screen is not wanted on the panel
#if NBT_WAL_DISPLAY
    bool shownBare_ = false; // asked to show with no window to show (showManager())
    void closeBare();
#endif
    char frontApp_[sizeof(UiController::target)] = {}; // the app the phone put the manager over
    char keptApp_[sizeof(UiController::target)] = {};  // paused for a short iDrive display
    char resuming_[sizeof(UiController::target)] = {}; // its start asked, not yet answered
    uint64_t keptMs_ = 0;
    char keepPath_[96] = {}; // the signal path's keep marker (brief_aside.hpp)
    bool updating_;
    bool readySent_;
    bool closing_;
    bool closed_;
    const char *exitReason_;
    char screenFailure_[18] = {}; // start.screen. plus up to four digits
    const char *failedAt_;        // static or session-owned, NULL while nothing failed
};

} // namespace gui
} // namespace nbt

#endif
