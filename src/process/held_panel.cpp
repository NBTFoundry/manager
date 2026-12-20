// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/held_panel.hpp"

#include "nbt/bridge_hold.h"
#include "nbt/core/system.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/display/wal.hpp"
#include "nbt/log.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

namespace nbt {
namespace process {
namespace {

const long kTurnMs = 50;
// A composition LayerManager could not make yet: the picture without a
// window (it is posted after the request), or no answer.
const uint64_t kWaitingMs = 250;
// The manager's window on the layer, or an order LayerManager refused.
const uint64_t kRetryMs = 1000;
// ...though the manager's window soon after a new request: it may be handing
// this application the panel (src/gui/gui_panel.cpp).
const uint64_t kHandingMs = 5000;

const char *const kViews[] = {"hidden", "shown", "shown under iDrive's favourites bar"};

void napMs(long ms) {
    const struct timespec pause = {0, ms * 1000000L};
    nanosleep(&pause, NULL);
}

uint64_t nowMs() {
    const core::Result<uint64_t> now = core::monotonicMs();
    return now.get() ? now.value() : 0;
}

} // namespace

HeldPanel::HeldPanel() : thread_(), running_(false), stopping_(0), fd_(-1) {
    app_[0] = 0;
}

HeldPanel::~HeldPanel() {
    stop();
}

bool HeldPanel::start(const char *app, int holdFd) {
    stop();
    if (!app || holdFd < 0 || snprintf(app_, sizeof(app_), "%s", app) >= int(sizeof(app_))) {
        return false;
    }
    fd_ = fcntl(holdFd, F_DUPFD, 10);
    if (fd_ < 0 || fcntl(fd_, F_SETFD, FD_CLOEXEC)) {
        if (fd_ >= 0) {
            close(fd_);
            fd_ = -1;
        }
        nbt_logf("host %s: no panel composition (errno %d)", app_, errno);
        return false;
    }
    stopping_ = 0;
    // The host's signals stay with its loop.
    sigset_t all, previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    running_ = pthread_create(&thread_, NULL, &HeldPanel::entry, this) == 0;
    const int error = errno;
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    if (!running_) {
        nbt_logf("host %s: no panel composition (errno %d)", app_, error);
        close(fd_);
        fd_ = -1;
    }
    return running_;
}

void HeldPanel::stop() {
    if (!running_) {
        return;
    }
    stopping_ = 1;
    pthread_join(thread_, NULL);
    running_ = false;
    close(fd_);
    fd_ = -1;
}

void *HeldPanel::entry(void *self) {
    static_cast<HeldPanel *>(self)->run();
    return NULL;
}

void HeldPanel::run() {
    display::PanelComposer composer;
    display::PanelComposer::View want = display::PanelComposer::kHidden;
    int applied = -1; // the view on the layer, -1 none yet
    int failed = -1;  // the last result logged for `want`
    bool requested = false;
    uint64_t sequence = 0, dueMs = 0, wantMs = 0;
    nbt_hold_word last = NBT_HOLD_RELEASE;
    while (!stopping_) {
        char line[NBT_HOLD_LINE_MAX + 1];
        uint64_t seen = 0;
        nbt_hold_word word = NBT_HOLD_RELEASE;
        const ssize_t n = pread(fd_, line, sizeof(line), 0);
        if (n > 0 && !nbt_hold_request_parse(line, static_cast<size_t>(n), &seen, &word) &&
            (!requested || seen != sequence || word != last)) {
            requested = true;
            sequence = seen;
            last = word;
            const display::PanelComposer::View next =
                word == NBT_HOLD_HOLD   ? display::PanelComposer::kShown
                : word == NBT_HOLD_PEEK ? display::PanelComposer::kPeek
                                        : display::PanelComposer::kHidden;
            if (next != want) {
                want = next;
                failed = -1;
                dueMs = 0; // at once
                wantMs = nowMs();
            }
        }
        const uint64_t now = nowMs();
#if NBT_WAL_DISPLAY
        // WAL must monitor camera/video notices throughout the hold.
        if (display::walScreen() && applied == display::PanelComposer::kShown &&
            want == display::PanelComposer::kShown &&
            composer.apply(want) != display::PanelComposer::kDone) {
            applied = -1;
            dueMs = now + kWaitingMs;
        }
#endif
        if (int(want) != applied && now >= dueMs) {
            if (want == display::PanelComposer::kHidden && !composer.composed()) {
                applied = want; // nothing shown yet: iDrive has it already
            } else {
                applied = -1; // whatever the result, the layer may have changed
                const display::PanelComposer::Result result = composer.apply(want);
                const uint64_t took = nowMs() - now;
                if (result == display::PanelComposer::kDone) {
                    nbt_logf("host %s: panel %s (%llu ms)", app_, kViews[want],
                             static_cast<unsigned long long>(took));
                    applied = want;
                } else {
                    const bool soon =
                        result == display::PanelComposer::kWaiting ||
                        (result == display::PanelComposer::kBusy && now < wantMs + kHandingMs);
                    dueMs = nowMs() + (soon ? kWaitingMs : kRetryMs);
                    if (failed != int(result)) {
                        failed = result;
                        nbt_logf("host %s: panel not %s yet: %s", app_, kViews[want],
                                 result == display::PanelComposer::kWaiting
                                     ? "no window on its picture, or no answer from LayerManager"
                                 : result == display::PanelComposer::kBusy
                                     ? "the manager's window has the screen"
                                     : "LayerManager did not take the order");
                    }
                }
            }
        }
        napMs(kTurnMs);
    }
    // The application is about to stop: iDrive first.
    if (composer.composed() &&
        composer.apply(display::PanelComposer::kHidden) == display::PanelComposer::kDone) {
        nbt_logf("host %s: panel back with iDrive", app_);
    }
}

} // namespace process
} // namespace nbt
