// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_APP_ICONS_HPP
#define NBT_GUI_APP_ICONS_HPP

#include "lvgl.h"

namespace nbt {
namespace gui {

void appIconsStart(const char *root);
/* Applications may have changed: each one's record is read again when it is
 * next asked for. Not read otherwise: the view is built on every turn of the
 * GUI's loop, with every installed application in it. */
void appIconsRefresh();
/* Decodes one icon not shown yet, for a quiet moment. */
void appIconsPrepare();
/* The files are read on a thread of their own (file_work.hpp): with a slow disk a name or an
 * icon comes later than its entry. This changes when a picture drawn without is there. */
unsigned appIconsSerial();
/* Some application's name is not known yet, and being read. */
bool appIconsReading();
unsigned char reviewIcon(const char *digest);
unsigned char appIcon(const char *id);
const char *appIconName(unsigned char index);
const char *appDisplayName(const char *id);
const lv_image_dsc_t *appIconImage(unsigned char index, bool large);
const lv_image_dsc_t *appIconPreview(unsigned char index);

} // namespace gui
} // namespace nbt
#endif
