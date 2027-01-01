// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_APP_ICON_PICTURE_HPP
#define NBT_GUI_APP_ICON_PICTURE_HPP

#include "lvgl.h"

#include <stdint.h>
#include <vector>

namespace nbt {
namespace gui {

/* An application's PNG (256x256) as the three pictures the menu draws: 48, 96 and 128 wide.
 * `pixels`: their memory, taken at the first call and kept by the caller. False: no such PNG. */
bool iconPicture(const std::vector<uint8_t> &png, unsigned char *&pixels,
                 lv_image_dsc_t (&images)[3]);

} // namespace gui
} // namespace nbt

#endif
