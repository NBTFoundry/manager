// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_STATUS_DRAW_HPP
#define NBT_GUI_STATUS_DRAW_HPP

#include "nbt/gui/ui_view.hpp"
#include "nbt/ui/renderer.hpp"

namespace nbt {
namespace gui {
namespace draw {

void resetStatusHits();
int statusItemAt(int x, int y);
uint32_t statusCardKey(const UiView &v);
int statusCard(const ui::DrawContext &where, const UiView &v);
int gamepadCard(const ui::DrawContext &where, const UiView &v);

} // namespace draw
} // namespace gui
} // namespace nbt

#endif
