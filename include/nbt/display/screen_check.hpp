// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_SCREEN_CHECK_HPP
#define NBT_DISPLAY_SCREEN_CHECK_HPP

#include <stdio.h>

namespace nbt {
namespace display {

/* `nbt-manager-launcher --screen-check` on the original NBT (docs/original-nbt.md, "Limits of
 * the display integration"): may a window of ours go on the screen now? WalServer's window table
 * read as show() reads it; one line to `out`, for the plugin's phone-open check:
 *   SCREEN free                    exit 0
 *   SCREEN busy 0x<id>             exit 1: the camera's or a video's window is visible
 *   SCREEN busy 0x0                exit 1: no z behind the videos and in front of iDrive
 *   SCREEN unknown <why>           exit 2: the table could not be read */
int screenCheckMain(FILE *out);

} // namespace display
} // namespace nbt

#endif
