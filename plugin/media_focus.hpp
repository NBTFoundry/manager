// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLUGIN_MEDIA_FOCUS_HPP
#define NBT_PLUGIN_MEDIA_FOCUS_HPP

#include "nbt/gui/brief_aside.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/log.h"

namespace nbt {
namespace plugin {

// Keep the window alive briefly after an unsolicited focus change. A Bluetooth
// update is evidence for one recovery attempt only after the native context
// is confirmed back where it was, with no navigation key or parking view.
struct MediaFocus {
    uint64_t lostMs;
    int previousContext;

    void lost(uint64_t now, int context) {
        lostMs = now;
        previousContext = context;
    }

    gui::HoldInterruption poll(uint64_t now, uint64_t mediaMs, uint64_t keyMs, int context,
                               uint64_t contextMs, bool safe) const {
        if (!lostMs || now < lostMs || now - lostMs >= 2250 || !safe ||
            (keyMs && keyMs + 300 >= lostMs)) {
            return gui::HoldYield;
        }
        if (now - lostMs >= 750 && mediaMs && mediaMs + 500 >= lostMs && mediaMs <= lostMs + 1000 &&
            previousContext >= 0 && context == previousContext && contextMs > lostMs) {
            return gui::HoldRecover;
        }
        return gui::HoldWait;
    }

    /* What iDrive shows while the manager is kept aside (nbt/gui/brief_aside.hpp). */
    gui::BriefHint brief(int context, bool contextSafe, bool carNeedsScreen, uint64_t keyMs) const {
        return gui::briefHint(context, contextSafe, carNeedsScreen, keyMs, lostMs);
    }

    unsigned holdActions(gui::HmiHold &hold, uint64_t now, bool running, uint64_t mediaMs,
                         uint64_t keyMs, int context, uint64_t contextMs, bool safe,
                         gui::BriefHint brief = gui::BriefNone) const {
        const bool kept = hold.kept;
        const unsigned actions =
            hold.poll(now, running, poll(now, mediaMs, keyMs, context, contextMs, safe), brief);
        if (actions & gui::HoldPause) {
            nbt_logf("Manager focus paused (context %d)", previousContext);
        }
        if (actions & gui::HoldKeepAside) {
            nbt_logf("Manager kept aside (context %d)", context);
        } else if (kept && (actions & gui::HoldAside)) {
            nbt_logf("Manager keep ended (context %d, %s)", context,
                     brief == gui::BriefCar      ? "the car needs the screen"
                     : brief == gui::BriefDriver ? "a key"
                                                 : "no hand-back");
        }
        if ((actions & gui::HoldToParent) && lostMs == hold.leftMs && !hold.blank &&
            hold.phase == gui::HoldOpen) {
            nbt_logf("recovering Manager focus after Bluetooth media (context %d)", context);
        }
        return actions;
    }
};

} // namespace plugin
} // namespace nbt
#endif
