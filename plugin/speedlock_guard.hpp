// SPDX-License-Identifier: MPL-2.0
/* Crash guard for the RHMI speedlock bypass (mirrors plugin/entry_guard.hpp):
 * before calling IRhmiSpeedlockService::setSpeedlockDisabled, opens a 15 s
 * window on flash (state/manager/speedlock-guard). If iDrive stops while a
 * window is open, the bypass is turned off for this plugin build so iDrive
 * cannot boot-loop. STL-free, no heap. */
#ifndef NBT_PLUGIN_SPEEDLOCK_GUARD_HPP
#define NBT_PLUGIN_SPEEDLOCK_GUARD_HPP

#include <stdint.h>

namespace nbt {
namespace plugin {

/* False once a crash while armed disabled the bypass for this build. */
bool speedlockGuardAllows();
/* Opens the 15 s window on flash before invoking setSpeedlockDisabled. */
void speedlockGuardOpen(uint64_t now);
/* Closes and removes the guard file once iDrive has survived kSpeedlockGuardMs. */
void speedlockGuardPoll(uint64_t now);

static const uint64_t kSpeedlockGuardMs = 15000;

} // namespace plugin
} // namespace nbt

#endif
