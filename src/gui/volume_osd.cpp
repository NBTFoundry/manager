// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/volume_osd.hpp"

#include "nbt/display/layer_manager.hpp"
#include "nbt/log.h"
#include "nbt/most_input.h"
#include "nbt/ui/draw.hpp"
#include "nbt/ui/motion.hpp"

#include <string.h>
#include <unistd.h>

namespace nbt {
namespace gui {
namespace {

const uint64_t kHideMs = 1400u, kFadeInMs = 120u, kFadeOutMs = 220u;
const uint64_t kProbeMs = 300u;
const uint64_t kWaitSliceMs = 100u, kFrameMs = 33u;
const unsigned kMaxProbes = 10u;

} // namespace

VolumeOsd::VolumeOsd()
    : window_(), volumeFd_(-1), started_(false), overlayReady_(false), overlayFailed_(false),
      shown_(false), pending_(false), pct_(0), drawnPct_(-1), theme_(0), drawnTheme_(-1),
      drawnLevel_(0), lastSeq_(0), probeCount_(0), nextProbeMs_(0), shownAtMs_(0), hideAtMs_(0),
      pill_() {
}

VolumeOsd::~VolumeOsd() {
    stop();
}

bool VolumeOsd::start(int panelWidth, int panelHeight) {
    stop();
    if (panelWidth <= 0 || panelHeight <= 0) {
        return false;
    }
    if (!window_
             .open(panelWidth, panelHeight, display::kVolumeSurface, true, panelWidth, panelHeight)
             .ok()) {
        return false;
    }
    started_ = true;
    attachInput();
    clearSurface();
    return true;
}

void VolumeOsd::attachInput() {
    if (!started_ || volumeFd_ >= 0) {
        return;
    }
    volumeFd_ = nbt_most_input_volume_fd();
    if (volumeFd_ >= 0) {
        int ignoredPct = 0;
        (void)nbt_most_input_volume(&ignoredPct, &lastSeq_);
    }
}

void VolumeOsd::stop() {
    if (started_ && shown_) {
        clearSurface();
    }
    window_.close();
    pill_.release();
    volumeFd_ = -1;
    started_ = false;
    overlayReady_ = false;
    overlayFailed_ = false;
    shown_ = false;
    pending_ = false;
    drawnPct_ = drawnTheme_ = -1;
    drawnLevel_ = 0;
    probeCount_ = 0;
    nextProbeMs_ = 0;
    hideAtMs_ = 0;
}

void VolumeOsd::onVolume(int pct, uint64_t nowMs) {
    pct_ = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
    pending_ = true;
    if (!shown_) {
        shownAtMs_ = nowMs;
    }
    hideAtMs_ = nowMs + kHideMs;
}

void VolumeOsd::clearSurface() {
    Frame &f = window_.frame();
    if (f.valid()) {
        memset(f.pixels, 0, f.bytes);
        (void)window_.post();
    }
    shown_ = false;
    drawnLevel_ = 0;
}

/* 0..256 of the pill shows: it comes in at a volume step, stays kHideMs after
 * the last one, then fades. */
unsigned VolumeOsd::level(uint64_t nowMs) const {
    if (!ui::motion()) {
        return nowMs >= hideAtMs_ ? 0u : 256u;
    }
    const uint64_t since = nowMs > shownAtMs_ ? nowMs - shownAtMs_ : 0;
    const uint64_t in = since >= kFadeInMs ? 256u : since * 256u / kFadeInMs;
    const uint64_t past = nowMs > hideAtMs_ ? nowMs - hideAtMs_ : 0;
    const uint64_t out = past >= kFadeOutMs ? 0u : 256u - past * 256u / kFadeOutMs;
    return static_cast<unsigned>(in < out ? in : out);
}

void VolumeOsd::showPill(unsigned shown) {
    Frame &f = window_.frame();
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
    const Area area = {(f.width - pill_.width()) / 2, f.height - pill_.height() - margin,
                       pill_.width(), pill_.height()};
    if (pill_.put(f, area.x, area.y, shown) && window_.post(&area).ok()) {
        shown_ = true;
        drawnLevel_ = shown;
    }
}

void VolumeOsd::service(uint64_t nowMs, display::Placement &panel) {
    if (!started_) {
        return;
    }
    if (volumeFd_ >= 0) {
        char drain[32];
        while (read(volumeFd_, drain, sizeof(drain)) > 0) {
        }
        int pct = 0;
        uint32_t seq = 0;
        if (nbt_most_input_volume(&pct, &seq) && seq != lastSeq_) {
            lastSeq_ = seq;
            onVolume(pct, nowMs);
        }
    }
    if (panel.state() != display::Placement::OnPanel) {
        pending_ = false;
        if (shown_) {
            clearSurface();
        }
        return;
    }
    if (!overlayReady_ && !overlayFailed_ && nowMs >= nextProbeMs_) {
        nextProbeMs_ = nowMs + kProbeMs;
        if (display::surfaceBound(display::kVolumeSurface)) {
            if (display::attachOverlay(display::kVolumeSurface, panel.surface())) {
                overlayReady_ = true;
                panel.setOverlay(display::kVolumeSurface);
                nbt_logf("volume OSD: surface %d on top of surface %d", display::kVolumeSurface,
                         panel.surface());
            } else {
                overlayFailed_ = true;
                nbt_logf("volume OSD: LayerManager refused overlay order; disabled");
            }
        } else if (++probeCount_ >= kMaxProbes) {
            overlayFailed_ = true;
            nbt_logf("volume OSD: surface %d did not appear", display::kVolumeSurface);
        }
    }
    const bool changed = pending_ && (pct_ != drawnPct_ || theme_ != drawnTheme_);
    pending_ = false;
    if (!shown_ && !changed) {
        return;
    }
    const unsigned shown = level(nowMs);
    if (!shown && nowMs >= hideAtMs_) {
        clearSurface();
    } else if (changed || shown != drawnLevel_) {
        showPill(shown ? shown : 1u);
    }
}

uint64_t VolumeOsd::nextWakeMs(uint64_t nowMs) const {
    if (!started_ || !shown_) {
        return 0;
    }
    if (nowMs < shownAtMs_ + kFadeInMs || nowMs >= hideAtMs_) { // coming or fading: each frame
        return kFrameMs;
    }
    return hideAtMs_ - nowMs < kWaitSliceMs ? hideAtMs_ - nowMs : kWaitSliceMs;
}

} // namespace gui
} // namespace nbt
