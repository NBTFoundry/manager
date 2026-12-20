// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_KD_PROBE_HPP
#define NBT_DISPLAY_KD_PROBE_HPP

#include <stdio.h>

namespace nbt {
namespace display {

/* The original NBT's display probe, `nbt-manager-launcher --display-probe [options]`
 * (docs/original-nbt.md "Display probe"): `args` are the options after the verb. Writes its
 * lines to `out`; returns the exit status (0 done or stopped, 1 a step failed, 2 the unit's
 * display libraries are absent, 3 a call did not return by the deadline, 64 invalid options). */
int displayProbeMain(int count, char **args, FILE *out);

} // namespace display
} // namespace nbt

#endif
