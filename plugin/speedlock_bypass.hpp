// SPDX-License-Identifier: MPL-2.0
/* Opt-in RHMI app speedlock bypass inside HmiMain3D. Driven by plugin.cpp's
 * existing 1 s poll (no extra thread or timer); applies setSpeedlockDisabled
 * on boot when enabled and toggles live without a restart. */
#ifndef NBT_PLUGIN_SPEEDLOCK_BYPASS_HPP
#define NBT_PLUGIN_SPEEDLOCK_BYPASS_HPP

#include <stdint.h>

namespace nbt {
namespace plugin {

void pollSpeedlockBypass(uint64_t nowMs);

} // namespace plugin
} // namespace nbt

#endif
