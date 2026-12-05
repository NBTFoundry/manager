// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_INSTALL_VIEW_HPP
#define NBT_GUI_INSTALL_VIEW_HPP
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/ui_draw.hpp"
#include "nbt/gui/ui_fonts.hpp"
namespace nbt {
namespace gui {
void installIdentity(const UiController &ui, UiView &view);
namespace draw {
int installCard(lv_obj_t *screen, const Palette &colors, const UiView &view, const UiFonts &fonts,
                int32_t right, int32_t top, int32_t bottom);
void resetInstallHits();
int installItemAt(int x, int y);
} // namespace draw
} // namespace gui
} // namespace nbt
#endif
