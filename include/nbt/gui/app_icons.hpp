// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_APP_ICONS_HPP
#define NBT_GUI_APP_ICONS_HPP

#include "lvgl.h"

namespace nbt {
namespace gui {

void appIconsStart(const char *root);
unsigned char reviewIcon(const char *digest);
unsigned char appIcon(const char *id);
const char *appIconName(unsigned char index);
const char *appDisplayName(const char *id);
const lv_image_dsc_t *appIconImage(unsigned char index, bool large);
const lv_image_dsc_t *appIconPreview(unsigned char index);

} // namespace gui
} // namespace nbt
#endif
