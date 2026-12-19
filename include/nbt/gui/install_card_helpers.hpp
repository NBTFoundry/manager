// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_INSTALL_CARD_HELPERS_HPP
#define NBT_GUI_INSTALL_CARD_HELPERS_HPP

#include "nbt/gui/ui_view.hpp"
#include "nbt/ui/draw.hpp"
#include "nbt/ui/renderer.hpp"

namespace nbt {
namespace gui {
namespace draw {

enum InstallSymbolKind { SymbolCheck, SymbolCancel, SymbolOpen };

bool installCheck(lv_obj_t *parent, uint32_t color, int32_t x, int32_t y, int32_t side);
bool installSymbol(lv_obj_t *parent, uint32_t color, int32_t x, int32_t y, InstallSymbolKind kind);
bool installTimeline(const ui::DrawContext &where, const UiView &v, int32_t left, int32_t right,
                     int32_t y, bool names);
bool installParcel(lv_obj_t *parent, const ui::Palette &c, int32_t x, int32_t y, int32_t art);

} // namespace draw
} // namespace gui
} // namespace nbt

#endif
