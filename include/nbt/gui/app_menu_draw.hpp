// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_APP_MENU_DRAW_HPP
#define NBT_GUI_APP_MENU_DRAW_HPP

#include "nbt/gui/ui_draw.hpp"
#include "nbt/gui/ui_redraw.hpp"

namespace nbt {
namespace gui {
namespace draw {

void resetAppHits();
int appItemAt(int x, int y);
void appNameTime(UiView &view, uint64_t now);

int32_t appMenuHeader(lv_obj_t *screen, const Palette &colors, const UiView &view,
                      const lv_font_t *font, int32_t right, int32_t top);
int appGrid(lv_obj_t *screen, const Palette &colors, const UiView &view, const UiFonts &fonts,
            int32_t right, int32_t top, int32_t bottom, redraw::Drawn &drawn);
lv_obj_t *activeApp(const Palette &colors, lv_obj_t *parent, int32_t x, int32_t y, int32_t width,
                    int32_t height, bool focus, bool moving);

} // namespace draw
} // namespace gui
} // namespace nbt
#endif
