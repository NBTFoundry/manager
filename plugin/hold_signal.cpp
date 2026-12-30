// SPDX-License-Identifier: MPL-2.0
#include "hold_signal.hpp"

#include "app_return_poll.hpp"
#include "launcher_spawn.hpp"

#include <errno.h>

namespace nbt {
namespace plugin {
namespace {

uint64_t signalSequence = 0;
char keepPath[sizeof(gui::kHoldSignalPath) + 8];

} // namespace

void signalGui(gui::HoldSignal signal, gui::HoldKeep keep) {
    const uint64_t now = nowMs();
    signalSequence = now > signalSequence ? now : signalSequence + 1;
    // The marker first: the GUI reads it for the signal with its sequence.
    if (keep != gui::KeepNone &&
        (gui::holdKeepPath(gui::kHoldSignalPath, keepPath, sizeof(keepPath)) ||
         gui::holdKeepWrite(keepPath, signalSequence, keep))) {
        logError("cannot mark the manager window kept", errno);
    }
    if (gui::holdSignalWrite(gui::kHoldSignalPath, signalSequence, signal)) {
        logError("cannot signal the manager window", errno);
    }
    if (signal == gui::SignalAside) {
        appReturnAside(now); // the GUI names what it paused
    }
}

void signalHoldActions(unsigned actions) {
    if (actions & gui::HoldKeepAside) {
        signalGui(gui::SignalAside, gui::KeepAside);
    } else if (actions & gui::HoldAside) {
        signalGui(gui::SignalAside);
    }
    if (actions & gui::HoldResume) {
        appReturnResumed(); // back without the manager opening again
        signalGui(gui::SignalShow, gui::KeepResume);
    } else if (actions & gui::HoldShow) {
        signalGui(gui::SignalShow);
    }
    if (actions & gui::HoldPause) {
        signalGui(gui::SignalPause);
    }
}

} // namespace plugin
} // namespace nbt
