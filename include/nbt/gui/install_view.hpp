// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_INSTALL_VIEW_HPP
#define NBT_GUI_INSTALL_VIEW_HPP
#include "nbt/gui/ui_controller.hpp"
#include "nbt/ui/art.hpp"
#include "nbt/ui/renderer.hpp"
namespace nbt {
namespace gui {
void installIdentity(const UiController &ui, UiView &view);
/* The moving picture of the install card's state (the step under way, the
 * success), from the SDK kit; NULL when it shows none. */
const ui::Art *installArt(const UiView &view);
namespace draw {
/* The install review and progress card, drawn with the SDK kit's pieces
 * (nbt/ui/draw.hpp) under the page's title: a ui::Custom of the renderer's.
 * Its picture plays by itself (ui::draw::play). */
int installCard(const ui::DrawContext &where, const UiView &view);
uint32_t installCardKey(const UiView &view);
void resetInstallHits();
int installItemAt(int x, int y);
} // namespace draw
} // namespace gui
} // namespace nbt
#endif
