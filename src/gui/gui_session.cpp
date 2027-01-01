// SPDX-License-Identifier: MPL-2.0
/* Interactive manager GUI session and event loop; a client of the worker. */
#include "nbt/gui/gui_session.hpp"

#include "nbt/core/secure.hpp"
#include "nbt/core/system.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/display/wal.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/gui_stage.hpp"
#include "nbt/gui/selftest_ui.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/ui_renderer.hpp"
#include "nbt/log.h"
#include "nbt/most_input.h"
#include "nbt/platform/build.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/ui/qr.hpp"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace gui {
static const uint64_t kPreviewMs = 15000u, kHealthCheckMs = 45000u, kQuietMs = 1000u;

GuiSession::GuiSession()
    : config_(), client_(), channel_(client_), ui_(), view_(), shown_(), screen_(), volumeOsd_(),
      panel_(), plugin_(), capture_(), gamepad_(), language_(), theme_(), touchSocket_(),
      touchApp_(), touchTarget_(), touchConnectMs_(0), touchSinceMs_(0), touchSequence_(0),
      touchResetPending_(false), touchFrames_(), touchTracker_(60, 24, 320), nowMs_(0),
      deadlineMs_(0), heartbeatMs_(0), backHoldMs_(0), pacer_(), inputFd_(-1), lockFd_(-1),
      hidden_(true), updating_(false), heldForNext_(false), readySent_(false), overdue_(false),
      closing_(false), closed_(false), exitReason_("error"), failedAt_(NULL) {
}

GuiSession::~GuiSession() {
    closeSession();
}

int GuiSession::init(const GuiSessionConfig &config) {
    config_ = config;
    if (!ui_.init(config_.interfaceName, config_.port).ok()) {
        return -1;
    }
    ui_.setVersion(config_.version);
    return 0;
}

int GuiSession::drawUi(const UiView &view) {
    char link[256] = {0};
    ui::QrCode qr;
    const bool withQr = view.screen == Pairing &&
                        ui_.pairingLink(core::Span<char>(link, sizeof(link))).ok() &&
                        qr.encode(reinterpret_cast<const unsigned char *>(link), strlen(link), -1);
    UiRenderer renderer;
    Area changed = Area();
    const core::Status drawn =
        renderer.render(view, withQr ? &qr : NULL, screen_.frame(), &changed);
    const core::Status posted = drawn.ok() ? screen_.post(&changed) : drawn;
    core::secureClear(link, sizeof(link));
    if (!posted.ok()) {
        // Car, 0.5.3: the GUI ended here after a scroll on a package review.
        nbt_logf("%s failed: %s (errno %d); screen %s, %u items, focus %u",
                 drawn.ok() ? "showing the frame" : "drawing the screen", posted.message(),
                 posted.code(), screenName(view.screen), static_cast<unsigned>(view.itemCount),
                 static_cast<unsigned>(view.focus));
        return -1;
    }
    return 0;
}

int GuiSession::drawFrame(const UiView &view) {
    const core::Result<uint64_t> before = core::monotonicMs();
    if (drawUi(view)) {
        return -1;
    }
    const core::Result<uint64_t> after = core::monotonicMs();
    if (!before.get() || !after.get()) {
        return 0;
    }
    pacer_.drawn(before.value(), after.value());
    return 0;
}

// The launcher starts the worker and passes its channel; test builds may spawn
// one instead. The GUI never restarts it: a lost channel ends the GUI and the
// launcher restarts both.
core::Status GuiSession::startWorker() {
    core::Status status = core::Status::error(ENOTCONN, "no worker channel");
    if (config_.workerFd >= 0) {
        const int fd = config_.workerFd;
        config_.workerFd = -1;
        status = client_.attach(fd);
    }
#ifdef NBT_TESTING
    else if (config_.testWorker) {
        status = client_.spawnTest(config_.testWorker, config_.root);
    }
#endif
    if (!status.ok()) {
        return status;
    }
    nbt_logf("worker connected, pid %d", static_cast<int>(client_.pid())); // before its thread
    return channel_.start();
}

int GuiSession::start(bool &workerStarted, int lockFd) {
    lockFd_ = lockFd;
    setStage("start.init");
    makeRecords();
#if !NBT_EVO_ONLY // NBT EVO's car build stays as it was
    // A unit with no capture shim (the NBT, docs/original-nbt.md): no ring to watch, so
    // never the "shim not loaded" note. The focus hold keeps the knob and BACK there.
    if (!platform::unit().starterCfg) {
        config_.diagPath = NULL;
        nbt_logf("capture: no shim on this unit; MENU and OPTION also reach iDrive");
    }
#endif
    const core::Result<uint64_t> startMs = core::monotonicMs();
    language_.start(config_.root, config_.languagePath, ui_); // before any text is shown
    theme_.start(config_.root, config_.makePath);
    ui_.appMenu.start(config_.root);
    if (config_.recovered) {
        ui_.setNotice(text(T_RECOVERED));
    }
    errno = 0; // 0 in the log: the check failed without a system call's error
    if (!startMs.get() || !capture_.start(config_.capturePath, startMs.value()) ||
        !plugin_.start(config_.signalPath, config_.livenessPath, startMs.value())) {
        nbt_logf("liveness file %s: errno %d", config_.livenessPath, errno);
        noteFailure("start.liveness");
        return -1;
    }
    // At least 640x240: the panel's size over the largest whole scale, drawn at
    // density 2 (1440x540 on a 1440x540 panel); two buffers: none shown half drawn.
    setStage("start.screen");
#if NBT_WAL_DISPLAY
    display::gateStart(config_.root, config_.version); // the original NBT's car screen
#endif
#if NBT_WAL_DISPLAY
    screen_.onHang(displayHung, this);
#endif
    core::Status status = screen_.open(640, 240, display::kManagerSurface, false, 0, 0, 2, 2);
    if (!status.ok()) {
        nbt_logf("screen window: %s (errno %d)", status.message(), status.code());
        // dev79, 33 s after a boot: LayerManager answered nothing for 28 s, and
        // each restart held iDrive frozen again. One attempt; the driver retries.
        exitReason_ = status.code() == ENODEV ? "LayerManager did not answer" : exitReason_;
        if (status.code() == ENODEV) {
            return 1;
        }
        // The retained stage fits 32 characters including "closing.done (...)".
        const int code = status.code();
        snprintf(screenFailure_, sizeof(screenFailure_), "start.screen.%d",
                 code > 0 && code <= 9999 ? code : 0);
        noteFailure(screenFailure_);
        return -1;
    }
    if (firstFrame()) {
        return -1;
    }
    setStage("start.worker");
    status = startWorker();
    workerStarted = status.ok();
    if (!workerStarted) {
        nbt_logf("worker unavailable: %s (errno %d)", status.message(), status.code());
        noteFailure("start.worker");
    }
    return workerStarted ? 0 : -1;
}
int GuiSession::stepWorkerAndUi() {
    if (!channel_.connected() && !channel_.busy()) { // a failed reply is taken first
        // Which request and why: "run.worker" alone left a car's report without a cause.
        const char *failure = channel_.failure() ? channel_.failure() : "run.worker";
        nbt_logf("worker channel lost; closing so the launcher restarts both (%s)", failure);
        exitReason_ = "worker channel lost";
        if (config_.readyFd >= 0 && !hidden_ && panel_.active(display::kManagerSurface)) {
            // On the screen: iDrive stays held, and the next GUI shows itself (the launcher).
            heldForNext_ = true;
            handLivenessToLauncher();
        }
        noteFailure(failure);
        return -1;
    }
    guiStep("run.input");
    const bool live = panel_.onPanel(display::kManagerSurface);
    if (!live) {
        ui_.holding = 0;
    }
    ui_.clockMs = nowMs_;
    ui_.managerPlacing = panel_.active(display::kManagerSurface) && !live; // the self test waits
    if (inputFd_ >= 0) {
        const int inputs = ui_.readInputFd(inputFd_, live);
        if (inputs < 0) {
            close(inputFd_);
            inputFd_ = -1;
            ui_.holding = 0;
        } else if (inputs > 0 && live) {
            deadlineMs_ = nowMs_ + kIdleMs;
        }
#if NBT_WAL_DISPLAY
        leaveAppOnMenu();
        closeBare();
#endif
    }
    if (gamepad_.poll(ui_, nowMs_, live)) {
        deadlineMs_ = nowMs_ + kIdleMs;
    }
    serviceTouch();
    shortcutStartPoll(ui_, nowMs_);
    selfTestStartPoll(ui_, nowMs_);
    guiStep("run.screen");
    gatherStatus(ui_, captureWatch_, gamepad_, inputFd_ >= 0);
    language_.poll(ui_, nowMs_);
    theme_.poll(nowMs_);
    ui_.pump(channel_);
    if (ui_.themeDirty) {
        ui_.themeDirty = false;
        theme_.refresh(nowMs_);
    }
    if (gamepad_.takeHandover()) {
        if (ui_.wantsExit()) { // closed in this very step: paused as one that starts
            ui_.handover = 1;  // (pauseStartingApp)
        } else {
            handOver();
        }
    }
    ui_.appMenu.poll(ui_);
    ui_.logChanges();
    if (!ui_.view(view_).ok()) {
        noteFailure("run.view");
        return -1;
    }
    volumeOsd_.setTheme(view_.theme);
    UiRenderer::prepare(view_, nowMs_);
    // A change waits for the next frame slot (waitInput wakes for it).
    if (ui_.launching[0] && hidden_ && !startShown()) {
        ui_.launching[0] = 0; // its picture has the panel: the list when the manager shows again
    }
    if ((!hidden_ || startShown()) && view_ != shown_ && pacer_.due(nowMs_)) {
        guiStep("run.frame");
        if (drawFrame(view_)) {
            noteFailure("run.frame");
            return -1;
        }
        shown_ = view_;
    } else if (!hidden_ && deadlineMs_ >= kIdleMs && nowMs_ >= deadlineMs_ - kIdleMs + kQuietMs) {
        appIconsPrepare(); // no key for a moment: the icons further down the menu
    }
    return 0;
}

int GuiSession::run(int inputFd, const volatile sig_atomic_t &stopping) {
    inputFd_ = inputFd;
    volumeOsd_.attachInput();
    gamepad_.start(config_.root);
    const core::Result<uint64_t> startNow = core::monotonicMs();
    if (!startNow.get()) {
        return failRun("run.clock");
    }
    nowMs_ = heartbeatMs_ = startNow.value();
    display::setWaitHook(&GuiSession::beatWhileWaiting, this);
    setStage("running");
    deadlineMs_ =
        nowMs_ + (inputFd_ >= 0 ? kIdleMs : (config_.readyFd >= 0 ? kHealthCheckMs : kPreviewMs));
    if (showHandedOver()) {
        return failRun("run.show");
    }
    while (!stopping && !wantsExit()) {
        // Each way out on an error says which (car, 0.10.0: a bare "exit (error)").
        const core::Result<uint64_t> now = core::monotonicMs();
        errno = 0;
        guiStep("run.liveness");
        if (!now.get() || !plugin_.beat(now.value())) {
            nbt_logf("GUI loop: %s (errno %d)", now.get() ? "liveness not written" : "no clock",
                     errno);
            return failRun(now.get() ? "run.liveness" : "run.clock");
        }
        nowMs_ = now.value();
        bool shouldExit = false;
        errno = 0;
        guiStep("run.signal"); // the steps below name themselves
        // The step names what failed in the crash record (closeSession()).
        const char *failed = pollHoldSignal(shouldExit)                  ? "run.signal"
                             : (!shouldExit && servicePanel(shouldExit)) ? "run.panel"
                             : (!shouldExit && stepWorkerAndUi())
                                 ? (failedAt_ ? failedAt_ : "run.screen")
                                 : NULL;
        if (failed) {
            nbt_logf("GUI loop: %s failed (errno %d)", failed, errno);
            return failRun(failed);
        }
        if (shouldExit) {
            break;
        }
        if (endForUpdate()) {
            break;
        }
        if ((ui_.updating() || ui_.phoneBusy || panel_.active(display::kAppSurface)) &&
            deadlineMs_ < nowMs_ + kIdleMs) {
            deadlineMs_ = nowMs_ + kIdleMs;
        }
        if (nowMs_ >= deadlineMs_) {
            exitReason_ = inputFd_ >= 0 ? "idle" : "preview ended";
            break;
        }
        errno = 0;
        guiStep("run.ready");
        if (sendReadyHeartbeat()) {
            nbt_logf("GUI loop: heartbeat not written (errno %d)", errno);
            return failRun("run.ready");
        }
        guiStep("run.wait");
        if (waitInput()) {
            nbt_logf("GUI loop: wait failed (errno %d)", errno);
            return failRun("run.wait");
        }
    }
    if (!stopping) {
        pauseStartingApp();
    }
    exitReason_ = stopping ? "signal" : (ui_.wantsExit() ? "closed by the user" : exitReason_);
    return finishRun(0);
}

} // namespace gui
} // namespace nbt
