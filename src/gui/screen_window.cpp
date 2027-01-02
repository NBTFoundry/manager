// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/screen_window.hpp"
#include "screen_gles.hpp"

#include "nbt/display/layer_manager.hpp"
#include "nbt/platform/unit.hpp"
#if NBT_WAL_DISPLAY
#include "nbt/app/video_kd.hpp"
#endif

#include <errno.h>
#include <new>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {

ScreenWindow::ScreenWindow()
    : context_(NULL), window_(NULL), buffers_(), pixels_(), stale_(), bufferCount_(0), canvas_(),
      frame_(), target_(), scale_(1), offsetX_(0), offsetY_(0), visible_(false), headless_(false),
      surface_(0), failure_()
#if NBT_WAL_DISPLAY
      ,
      kd_(), deadline_(), kdShown_(false)
#endif
{
}

ScreenWindow::~ScreenWindow() {
    close();
}

core::Status ScreenWindow::open(int width, int height, int surface, bool alpha, int panelWidth,
                                int panelHeight, int density, int buffers) {
    close();
    const int askedWidth = width, askedHeight = height;
    if (buffers != 1 && buffers != 2) {
        return core::Status::error(EINVAL, "invalid window buffer count");
    }
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || surface < 0) {
        return core::Status::error(EINVAL, "invalid window size");
    }
    if (platform::unit().screen == platform::kWal) {
#if NBT_WAL_DISPLAY
        if (display::walScreen() && surface && !alpha &&
            openKd(width, height, surface, density).ok()) {
            return core::Status();
        }
#endif
        return openHeadless(width, height);
    }
    // A surface window fills the panel, its source and destination regions
    // equal, as NBT-AAD's windows do: LayerManager scaling is unproven on the
    // car, so the frame is scaled here. display::show() draws the whole panel
    // from it, so without the panel's size there is no such window.
    int windowWidth = panelWidth > 0 ? panelWidth : width;
    int windowHeight = panelHeight > 0 ? panelHeight : height;
    if (surface && (panelWidth <= 0 || panelHeight <= 0) &&
        !display::panelSize(windowWidth, windowHeight)) {
        return core::Status::error(ENODEV, "panel size unknown or smaller than the frame");
    }
    if (surface && (windowWidth < width || windowHeight < height)) {
        return core::Status::error(ENODEV, "panel size unknown or smaller than the frame");
    }
    // The frame takes the whole panel at the largest whole scale that keeps it
    // at least width x height: 720x270 at scale 2 on a 1440x540 panel, where a
    // 640x240 one left black borders (car, 0.12.0: "too small" next to the
    // applications, which fill the panel).
    const int scale = surface
                          ? (windowWidth / width < windowHeight / height ? windowWidth / width
                                                                         : windowHeight / height)
                          : 1;
    // Density 2: half that scale, so the frame is the panel's own size on a car
    // (user, 1 Dec: the applications draw sharper than the manager's menu).
    const int upscale = density >= 2 && scale % 2 == 0 ? scale / 2 : scale;
    if (surface) {
        width = windowWidth / upscale;
        height = windowHeight / upscale;
    }
    frame_.width = static_cast<size_t>(width);
    frame_.height = static_cast<size_t>(height);
    frame_.stride = frame_.width * 4;
    frame_.bytes = frame_.stride * frame_.height;
    canvas_.reset(new (std::nothrow) unsigned char[frame_.bytes]);
    if (!canvas_) {
        frame_ = Frame();
        return core::Status::error(ENOMEM, "no memory for the window's frame");
    }
    memset(canvas_.get(), 0, frame_.bytes);
    frame_.pixels = canvas_.get();
    char id[16];
    snprintf(id, sizeof(id), "%d", surface);
    int size[2] = {windowWidth, windowHeight};
    int usage = alpha ? (NBT_SCREEN_USAGE_NATIVE | NBT_SCREEN_USAGE_WRITE) : NBT_SCREEN_USAGE_WRITE;
    int format = alpha ? NBT_SCREEN_FORMAT_RGBA8888 : NBT_SCREEN_FORMAT_RGBX8888;
    if (screen_create_context(&context_, NBT_SCREEN_APPLICATION_CONTEXT) ||
        screen_create_window(&window_, context_) ||
        (surface && screen_set_window_property_cv(window_, NBT_SCREEN_PROPERTY_ID_STRING,
                                                  static_cast<int>(strlen(id)), id)) ||
        screen_set_window_property_iv(window_, NBT_SCREEN_PROPERTY_USAGE, &usage) ||
        screen_set_window_property_iv(window_, NBT_SCREEN_PROPERTY_FORMAT, &format) ||
        screen_set_window_property_iv(window_, NBT_SCREEN_PROPERTY_BUFFER_SIZE, size) ||
        screen_set_window_property_iv(window_, NBT_SCREEN_PROPERTY_SIZE, size)) {
        const core::Status failure = core::Status::fromErrno("screen window creation failed");
        close(); // destroying the partial window can overwrite errno
        const int code = failure.code();
        // Reuse the single-buffer fallback once, without another LayerManager wait.
        if (buffers == 2 && (code == EBUSY || code == EAGAIN || code == EINTR)) {
            return open(askedWidth, askedHeight, surface, alpha, windowWidth, windowHeight, density,
                        1);
        }
        return failure;
    }
    target_.width = static_cast<size_t>(windowWidth);
    target_.height = static_cast<size_t>(windowHeight);
    core::Status status = openBuffers(buffers);
    if (!status.ok() && buffers == 2) { // Screen may refuse a second buffer: one, as before
        close();
        return open(askedWidth, askedHeight, surface, alpha, windowWidth, windowHeight, density, 1);
    }
    if (!status.ok()) {
        close();
        return status;
    }
    scale_ = target_.width / frame_.width < target_.height / frame_.height
                 ? target_.width / frame_.width
                 : target_.height / frame_.height;
    offsetX_ = (target_.width - frame_.width * scale_) / 2;
    offsetY_ = (target_.height - frame_.height * scale_) / 2;
    surface_ = surface;
    return core::Status();
}

core::Status ScreenWindow::openHeadless(int width, int height) {
    frame_.width = static_cast<size_t>(width);
    frame_.height = static_cast<size_t>(height);
    frame_.stride = frame_.width * 4;
    frame_.bytes = frame_.stride * frame_.height;
    canvas_.reset(new (std::nothrow) unsigned char[frame_.bytes]);
    if (!canvas_) {
        frame_ = Frame();
        return core::Status::error(ENOMEM, "no memory for the window's frame");
    }
    memset(canvas_.get(), 0, frame_.bytes);
    frame_.pixels = canvas_.get();
    target_.width = frame_.width;
    target_.height = frame_.height;
    headless_ = true;
    return core::Status();
}

core::Status ScreenWindow::openBuffers(int count) {
    nbt_screen_buffer buffers[2] = {NULL, NULL};
    if (screen_create_window_buffers(window_, count) ||
        screen_get_window_property_pv(window_, NBT_SCREEN_PROPERTY_RENDER_BUFFERS,
                                      reinterpret_cast<void **>(buffers))) {
        return core::Status::fromErrno("screen window creation failed");
    }
    for (int i = 0; i < count; ++i) {
        void *pixels = NULL;
        int stride = 0, bytes = 0;
        if (!buffers[i] ||
            screen_get_buffer_property_pv(buffers[i], NBT_SCREEN_PROPERTY_POINTER, &pixels) ||
            screen_get_buffer_property_iv(buffers[i], NBT_SCREEN_PROPERTY_STRIDE, &stride) ||
            screen_get_buffer_property_iv(buffers[i], NBT_SCREEN_PROPERTY_SIZE, &bytes) ||
            !pixels || stride <= 0 || bytes <= 0 ||
            (i && (static_cast<size_t>(stride) != target_.stride ||
                   static_cast<size_t>(bytes) != target_.bytes))) {
            return core::Status::error(EINVAL, "invalid screen buffer");
        }
        target_.pixels = static_cast<unsigned char *>(pixels);
        target_.stride = static_cast<size_t>(stride);
        target_.bytes = static_cast<size_t>(bytes);
        if (!target_.valid()) {
            return core::Status::error(EINVAL, "invalid screen buffer");
        }
        memset(pixels, 0, target_.bytes); // black around the frame
        buffers_[i] = buffers[i];
        pixels_[i] = static_cast<unsigned char *>(pixels);
        const Area whole = {0, 0, frame_.width, frame_.height};
        stale_[i] = whole;
    }
    bufferCount_ = count;
    return core::Status();
}

void ScreenWindow::copy(const Area &area, unsigned char *pixels) {
    // open() checked that frame_ times scale_, at the offsets, fits the buffers.
    const size_t rowBytes = area.width * scale_ * 4;
    for (size_t y = area.y; y < area.y + area.height; ++y) {
        const unsigned char *source = frame_.pixels + y * frame_.stride + area.x * 4;
        unsigned char *row =
            pixels + (offsetY_ + y * scale_) * target_.stride + (offsetX_ + area.x * scale_) * 4;
        if (scale_ == 1) {
            memcpy(row, source, rowBytes);
        } else {
            for (size_t x = 0; x < area.width; ++x) {
                for (size_t k = 0; k < scale_; ++k) {
                    memcpy(row + (x * scale_ + k) * 4, source + x * 4, 4);
                }
            }
        }
        for (size_t k = 1; k < scale_; ++k) {
            memcpy(row + k * target_.stride, row, rowBytes);
        }
    }
}

core::Status ScreenWindow::post(const Area *changed) {
    failure_[0] = 0;
    const core::Status status = postFrame(changed);
    if (!status.ok() && !failure_[0]) {
        snprintf(failure_, sizeof(failure_), "%s %d", status.message(), status.code());
    }
    return status;
}

core::Status ScreenWindow::postFrame(const Area *changed) {
#if NBT_WAL_DISPLAY
    if (kd_) {
        return postKd(changed);
    }
#endif
    if (headless_ && canvas_) {
        return core::Status();
    }
    if (!window_ || !bufferCount_ || !canvas_) {
        return core::Status::error(EBADF, "screen window is closed");
    }
    Area area = {0, 0, frame_.width, frame_.height};
    if (changed) {
        if (changed->empty()) {
            return core::Status();
        }
        if (changed->x >= frame_.width || changed->y >= frame_.height ||
            changed->width > frame_.width - changed->x ||
            changed->height > frame_.height - changed->y) {
            return core::Status::error(EINVAL, "changed area outside the frame");
        }
        area = *changed;
    }
    int index = 0;
    if (bufferCount_ == 2) { // the one Screen does not show
        nbt_screen_buffer render[2] = {NULL, NULL};
        if (screen_get_window_property_pv(window_, NBT_SCREEN_PROPERTY_RENDER_BUFFERS,
                                          reinterpret_cast<void **>(render))) {
            return core::Status::fromErrno("screen render buffer");
        }
        index = render[0] == buffers_[0] ? 0 : render[0] == buffers_[1] ? 1 : -1;
        if (index < 0) {
            return core::Status::error(EINVAL, "unknown screen render buffer");
        }
    }
    // This buffer also lacks what changed while the other one was shown.
    Area copied = stale_[index];
    copied.add(area);
    copy(copied, pixels_[index]);
    stale_[index] = Area();
    for (int i = 0; i < bufferCount_; ++i) {
        if (i != index) {
            stale_[i].add(area);
        }
    }
    const int rectangle[4] = {static_cast<int>(offsetX_ + copied.x * scale_),
                              static_cast<int>(offsetY_ + copied.y * scale_),
                              static_cast<int>(copied.width * scale_),
                              static_cast<int>(copied.height * scale_)};
    if (screen_post_window(window_, buffers_[index], 1, rectangle, 0)) {
        stale_[index] = copied; // posted nothing: still to copy
        return core::Status::fromErrno("screen post failed");
    }
    return core::Status();
}

core::Status ScreenWindow::setVisible(bool visible) {
#if NBT_WAL_DISPLAY
    const bool walWindow = kd_.get() != NULL; // shown by display::show(), as a surface window
#else
    const bool walWindow = false;
#endif
    if (headless_ || walWindow) {
        visible_ = visible;
        return core::Status();
    }
    if (!window_) {
        return core::Status::error(EBADF, "screen window is closed");
    }
    const int value = visible ? 1 : 0;
    if (!surface_ && screen_set_window_property_iv(window_, NBT_SCREEN_PROPERTY_VISIBLE, &value)) {
        return core::Status::fromErrno("screen visibility failed");
    }
    visible_ = visible;
    return core::Status();
}

void ScreenWindow::close() {
    if (window_ && visible_) {
        (void)setVisible(false);
    }
#if NBT_WAL_DISPLAY
    closeKd();
#endif
    headless_ = false;
    surface_ = 0;
    if (window_) {
        (void)screen_destroy_window(window_);
    }
    if (context_) {
        (void)screen_destroy_context(context_);
    }
    buffers_[0] = buffers_[1] = NULL;
    pixels_[0] = pixels_[1] = NULL;
    stale_[0] = stale_[1] = Area();
    bufferCount_ = 0;
    window_ = NULL;
    context_ = NULL;
    canvas_.reset();
    frame_ = Frame();
    target_ = Frame();
    scale_ = 1;
    offsetX_ = offsetY_ = 0;
    visible_ = false;
}

} // namespace gui
} // namespace nbt
