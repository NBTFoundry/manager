// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_VOLUME_PILL_HPP
#define NBT_GUI_VOLUME_PILL_HPP

#include "nbt/display/wal.hpp"
#include "nbt/gui/frame.hpp"
#include "nbt/ui/surface.hpp"

#include <memory>
#include <stddef.h>

namespace nbt {
namespace gui {

/* The volume bar's picture (volume_osd.hpp), drawn with the SDK's kit in the
 * theme and font of the manager's screen: a speaker, the bar in the theme's
 * accent, the figure. Kept between volume steps and put onto the overlay's
 * frame as much as it shows, so that it comes and fades without being drawn
 * again. */
class VolumePill {
public:
    VolumePill();
    ~VolumePill();

    /* Draws it for `pct` (0-100) in `theme` (a ui::Theme) at `density` (1, or 2
     * on a car's panel); false when it could not. */
    bool draw(int pct, int theme, int density);
    void release();
    size_t width() const {
        return width_;
    }
    size_t height() const {
        return height_;
    }
    /* Onto `frame` (B, G, R, A in memory, as the manager's own window) at
     * (x, y), `shown` (0..256) of it, colours multiplied by their alpha: it
     * fades whether the car blends them so or not. False when it does not fit. */
    bool put(Frame &frame, size_t x, size_t y, unsigned shown) const;
#if NBT_WAL_DISPLAY
    /* Over `frame`'s own pixels instead (the original NBT: drawn over the manager's frame, no
     * overlay window), `shown` (0..256) of it; its fourth byte left as it is. */
    bool blend(Frame &frame, size_t x, size_t y, unsigned shown) const;
#endif

private:
    VolumePill(const VolumePill &);
    VolumePill &operator=(const VolumePill &);

    std::unique_ptr<unsigned char[]> pixels_;
    ui::Surface surface_;
    size_t width_, height_;
};

} // namespace gui
} // namespace nbt

#endif
