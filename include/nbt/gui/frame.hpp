// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_FRAME_HPP
#define NBT_GUI_FRAME_HPP

#include "nbt/core/status.hpp"
#include "nbt/ui/frame.hpp"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace gui {

/* A rectangle of a frame's pixels (the SDK kit's). */
typedef ui::Area Area;

struct Frame {
    unsigned char *pixels;
    size_t bytes;
    size_t width;
    size_t height;
    size_t stride;

    bool valid() const;
    /* The same pixels as the SDK kit draws into (nbt/ui/frame.hpp). */
    ui::Frame kit() const {
        const ui::Frame f = {pixels, width, height, stride};
        return f;
    }
    core::Status fill(uint32_t color);
    core::Status text(const char *text, size_t x, size_t y, size_t scale, uint32_t color);
    core::Status message(const char *version);
    core::Status hello(const char *version, const char *color, const char *hint);
};

} // namespace gui
} // namespace nbt

#endif
