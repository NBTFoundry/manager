// SPDX-License-Identifier: MPL-2.0
/* The volume bar on the original NBT (volume_osd.hpp): WalServer's windows of ours are opaque
 * (KD windows without alpha: nbt/display/wal.hpp), so the bar has no window there. It is drawn
 * over the manager's own frames as they are presented (ScreenWindow::setOverlay), while the
 * menu is on the screen; over an application's window, none. iDrive's own volume popup lies in
 * its window, behind ours. */
#include "nbt/gui/volume_osd.hpp"

#if NBT_WAL_DISPLAY

#include "nbt/display/layer_manager.hpp"
#include "nbt/log.h"
#include "nbt/ui/draw.hpp"

namespace nbt {
namespace gui {

void VolumeOsd::startOver(ScreenWindow &menu) {
    stop();
    menu_ = &menu;
    started_ = true;
    attachInput();
    nbt_logf("volume OSD: over the menu's frames (no window of its own on this unit)");
}

bool VolumeOsd::drawOver(void *self, Frame &frame) {
    const VolumeOsd &osd = *static_cast<const VolumeOsd *>(self);
    return osd.pill_.blend(frame, osd.overX_, osd.overY_, osd.drawnLevel_);
}

void VolumeOsd::showOver(unsigned shown) {
    Frame &f = menu_->frame();
    const int density = ui::draw::density_for(f.width, f.height);
    if (!f.valid() || ((pct_ != drawnPct_ || theme_ != drawnTheme_ || !pill_.width()) &&
                       !pill_.draw(pct_, theme_, density))) {
        return;
    }
    drawnPct_ = pct_;
    drawnTheme_ = theme_;
    const size_t margin = static_cast<size_t>(density) * 14u;
    if (pill_.width() > f.width || pill_.height() + margin > f.height) {
        return;
    }
    overX_ = (f.width - pill_.width()) / 2;
    overY_ = f.height - pill_.height() - margin;
    const Area area = {overX_, overY_, pill_.width(), pill_.height()};
    drawnLevel_ = shown;
    if (menu_->setOverlay(drawOver, this, area) && menu_->post().ok()) {
        if (!shown_) {
            nbt_logf("volume OSD: %d%% over the menu", pct_);
        }
        shown_ = true;
    } else {
        hideOver(false);
    }
}

// The frame presented again without it, unless the menu has left the screen.
void VolumeOsd::hideOver(bool post) {
    (void)menu_->setOverlay(NULL, NULL, Area());
    if (post && shown_) {
        (void)menu_->post();
        nbt_logf("volume OSD: gone from the menu");
    }
    shown_ = false;
    drawnLevel_ = 0;
}

void VolumeOsd::serviceOver(uint64_t nowMs, display::Placement &panel) {
    if (panel.state() != display::Placement::OnPanel ||
        panel.surface() != display::kManagerSurface) {
        pending_ = false;
        intent_.reset();
        if (shown_) {
            hideOver(false);
        }
        return;
    }
    const bool changed = pending_ && (pct_ != drawnPct_ || theme_ != drawnTheme_);
    pending_ = false;
    if (!shown_ && !changed) {
        return;
    }
    const unsigned shown = level(nowMs);
    if (!shown && nowMs >= hideAtMs_) {
        hideOver(true);
    } else if (changed || shown != drawnLevel_) {
        showOver(shown ? shown : 1u);
    }
}

} // namespace gui
} // namespace nbt

#endif // NBT_WAL_DISPLAY
