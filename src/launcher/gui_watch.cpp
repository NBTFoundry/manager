// SPDX-License-Identifier: MPL-2.0
#include "nbt/launcher/gui_watch.hpp"

#include "nbt/display/wal.hpp"
#include "nbt/log.h"
#include "nbt/manager_supervisor.h"
#include "nbt/process.h"
#include "nbt/util.h"

#include <errno.h>
#include <stdio.h>
#include <time.h>

namespace nbt {
namespace launcher {
namespace {

// What a GUI that lost its worker needs to see it (a ping each second) and close; the time
// a closing GUI gets to end (NBT_PROCESS_EXIT_GRACE_MS).
const uint64_t kWorkerGoneMs = 3000;
const uint64_t kConfirmAgainMs = 15000;

// A GUI stuck in the display's driver may not end at once, nor its window with it.
void hideWindow() {
#if NBT_WAL_DISPLAY
    display::hideWindows();
#endif
}

core::Status failure(const char *message) {
    return core::Status::error(errno ? errno : EIO, message);
}

/* A GUI that ended, or was ended, with the liveness line handed to the launcher: iDrive stays
 * held and the next GUI shows itself. */
void keepHeld(bool trial, UpdateHandover &handover, Ended &ended) {
    if (!trial && handover.handed()) {
        handover.startBeats();
        ended = Ended::Held;
    }
}

} // namespace

core::Status watchGui(process::ChildProcess &gui, ManagerWorker &worker, SlotStore &store,
                      nbt_manager_state &state, bool &trial, UpdateHandover &handover, Ended &ended,
                      char *reason, size_t size, int &fault) {
    bool readyLogged = false, workerGone = false;
    uint64_t workerGoneMs = 0, confirmMs = 0;
    ended = Ended::Failed;
    fault = 0;
    const struct timespec pauseTime = {0, 100000000};
    for (;;) {
        uint64_t now;
        if (nbt_monotonic_ms(&now)) {
            return failure("monotonic clock failed");
        }
        core::Result<bool> running = gui.poll(now);
        if (gui.legacy().away_ms) {
            // The whole unit stood still, most likely. Simulator, 0.54.3: the
            // launcher ran first after it and ended a healthy GUI as silent,
            // with the report of crash-intake #46.
            nbt_logf("away %llu ms; the GUI's time limits start again",
                     static_cast<unsigned long long>(gui.legacy().away_ms));
        }
        if (!running.ok()) {
            fault = gui.legacy().fault;
            if (workerGone && fault == NBT_PROCESS_FAULT_HEARTBEAT) {
                // By design: a GUI whose worker is silent stops its heartbeat.
                fault = 0;
                snprintf(reason, size, "manager worker %s", worker.exitReason());
            } else {
                snprintf(reason, size, "%s",
                         gui.ready() ? "manager GUI heartbeat or lease lost"
                                     : "manager GUI not ready within " NBT_PROCESS_READY_TEXT);
            }
            hideWindow();
            // A display call that hangs ends the GUI after 2 s, as its silence does here after
            // 3 s: whichever comes first, before this stop or during it, the menu comes back.
            keepHeld(trial, handover, ended);
            const core::Status stopped = gui.stop();
            keepHeld(trial, handover, ended);
            return stopped;
        }
        if (!running.value()) {
            // Status 0 is the GUI's own clean end, never restarted: closed by
            // the user, idle, or ended at start (LayerManager silent, another
            // GUI running) before it said ready. A trial that has not run long
            // enough stays unconfirmed, so the next open rolls it back.
            if (gui.exitStatus() == 0 && !gui.exitSignal()) {
                nbt_logf(gui.ready() ? "GUI closed" : "GUI closed before it was ready");
                ended = Ended::Closed;
                return core::Status();
            }
            if (!trial && gui.exitStatus() == NBT_MANAGER_GUI_EXIT_UPDATE && !gui.exitSignal()) {
                handover.startBeats(); // first: the plugin's next look must find the manager
                nbt_logf("GUI closed for the manager update");
                ended = Ended::Update;
                return core::Status();
            }
            if (!gui.exitSignal()) {
                keepHeld(trial, handover, ended);
            }
            if (gui.exitSignal()) {
                snprintf(reason, size, "manager GUI terminated by signal %d", gui.exitSignal());
            } else {
                snprintf(reason, size, "manager GUI exited with status %d", gui.exitStatus());
            }
            return core::Status();
        }
        if (!workerGone && !worker.running()) {
            // Not the GUI's failure yet, nor the worker's: at a close the worker, whose
            // channel the GUI closed, is gone a moment before the GUI is (cars: "manager
            // worker exited with status 1" for a manager the driver had closed).
            workerGone = true;
            workerGoneMs = now;
        }
        // A GUI that has let go of its pipe or lease is ending: poll() gives it its time.
        if (workerGone && !gui.legacy().closed &&
            (now < workerGoneMs || now - workerGoneMs >= kWorkerGoneMs)) {
            snprintf(reason, size, "manager worker %s", worker.exitReason());
            hideWindow();
            return gui.stop();
        }
#if NBT_WAL_DISPLAY
        if (gui.ready() && !gui.legacy().closed && now >= gui.legacy().last_heartbeat_ms) {
            (void)display::guardCamera(now - gui.legacy().last_heartbeat_ms);
        }
#endif
        if (!readyLogged && gui.ready()) {
            readyLogged = true;
            // The GUI holds byte 0 of gui.lock by now; byte 1 lets the launcher
            // keep iDrive held should this GUI end for a manager update.
            if (trial) {
                handover.release();
            } else {
                (void)handover.arm();
            }
            nbt_logf(
                "GUI ready after %llu ms",
                static_cast<unsigned long long>(gui.legacy().ready_ms - gui.legacy().started_ms));
        }
        // A worker that hangs lets the GUI beat until it gives up on it, after the check: an
        // update confirmed by then had no release left to go back to.
        if (trial && now >= confirmMs && gui.healthy(now, NBT_MANAGER_CHECK_MS) &&
            !handover.workerOverdue()) {
            core::Status status = store.confirm(gui.legacy(), now);
            if (!status.ok()) {
                // A full disk, most likely: the menu runs, so it stays, on trial.
                nbt_logf("%s (errno %d); tried again in %u s", status.message(), status.code(),
                         static_cast<unsigned>(kConfirmAgainMs / 1000));
                confirmMs = now + kConfirmAgainMs;
            } else {
                trial = false;
                if (!store.load(state).ok()) {
                    return failure("manager state reload failed");
                }
                (void)handover.arm(); // confirmed: as a GUI started off trial
            }
        }
        if (!trial && state.restarts && gui.ready() && now >= gui.legacy().ready_ms &&
            now - gui.legacy().ready_ms >= 60000) {
            const core::Status status = store.clearRestarts();
            if (!status.ok()) {
                nbt_logf("restart count kept: %s (errno %d)", status.message(), status.code());
            }
            state.restarts = 0;
            state.restart_epoch = 0;
        }
        nanosleep(&pauseTime, NULL);
    }
}

} // namespace launcher
} // namespace nbt
