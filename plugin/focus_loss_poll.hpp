// SPDX-License-Identifier: MPL-2.0
/* iDrive taking its screen back from the manager or an application of ours,
 * in the debug log (nbt/gui/focus_loss.hpp): the plugin's focus callbacks,
 * its focus events and its polls feed one tracker. Plugin-safe. */
#ifndef NBT_PLUGIN_FOCUS_LOSS_POLL_HPP
#define NBT_PLUGIN_FOCUS_LOSS_POLL_HPP

#include "capture_diag.hpp"
#include "media_focus.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "phone_runtime.hpp"

#include <stdint.h>

namespace nbt {
namespace plugin {

/* The blank state 14's focus, before `hold` and `appHold` take it: logged,
 * and a loss of what was shown on it noted (also for `media`). */
void blankFocus(bool focused, uint64_t nowMs, const gui::HmiHold &hold, const gui::AppHold &appHold,
                const PhoneRuntime &phone, MediaFocus &media);
/* The parent state 15's focus, logged: gained right after a loss, BACK. */
void parentFocus(bool focused, uint64_t nowMs);
/* The focus events a hold's actions send: a release is the plugin's own. */
void focusActionsSent(unsigned actions, uint64_t nowMs);
/* Each poll, after pollCaptureDiag: the line once due. */
void pollFocusLoss(uint64_t nowMs, const PhoneRuntime &phone, const CaptureDiagLogState &capture);

} // namespace plugin
} // namespace nbt

#endif
