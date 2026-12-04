// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_APP_ICONS_HPP
#define NBT_GUI_APP_ICONS_HPP

#include "lvgl/lvgl.h"

namespace nbt {
namespace gui {

unsigned char appIcon(const char *id);
const char *appIconName(unsigned char index);
const lv_image_dsc_t *appIconImage(unsigned char index, bool large);

} // namespace gui
} // namespace nbt
#endif
