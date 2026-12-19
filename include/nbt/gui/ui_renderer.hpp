// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_UI_RENDERER_HPP
#define NBT_GUI_UI_RENDERER_HPP

#include "nbt/core/status.hpp"
#include "nbt/gui/frame.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/ui/qr.hpp"

namespace nbt {
namespace gui {

/* Draws a view into a frame with the SDK's UI kit (nbt/ui/renderer.hpp). The
 * frame keeps what the last call drew there: the next call redraws only what
 * changed (the title, the lines, the progress bar, the list's rows that
 * differ; everything when the layout, the theme or the language did, or the
 * frame is another one). */
class UiRenderer {
public:
    static void prepare(UiView &view, uint64_t now);
    /* `changed`, when given: the part of the frame drawn (empty: none). */
    core::Status render(const UiView &view, const ui::QrCode *qr, Frame &frame,
                        Area *changed = NULL);
    /* The next render draws the whole frame: its pixels were changed
     * elsewhere (a window opened again). */
    static void invalidate();
    /* The item of the last frame's list at a point of the frame, or -1. */
    static int itemAt(int x, int y);
    enum DialogHit { DialogNone, DialogItem, DialogOutside };
    static DialogHit dialogAt(int x, int y, size_t &index);
    static bool inAppsStatusBand(int x, int y, int frameHeight);
    /* That list's row height in frame pixels (a usual one without a list). */
    static int rowHeight();
};

} // namespace gui
} // namespace nbt

#endif
