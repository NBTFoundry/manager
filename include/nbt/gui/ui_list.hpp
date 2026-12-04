// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_UI_LIST_HPP
#define NBT_GUI_UI_LIST_HPP

#include "nbt/gui/ui_draw.hpp"
#include "nbt/gui/ui_redraw.hpp"

namespace nbt {
namespace gui {
namespace draw {

void resetListHit();
int listItemAt(int x, int y);
int listRowHeight();
int renderList(lv_obj_t *screen, const UiView *view, const lv_font_t *font, int32_t right,
               int32_t top, size_t frameHeight, const Palette &colors, redraw::Drawn &drawn);

} // namespace draw
} // namespace gui
} // namespace nbt
#endif
