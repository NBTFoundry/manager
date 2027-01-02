// SPDX-License-Identifier: MPL-2.0
/* ScreenWindow on the original NBT (screen_window.hpp): a KD window of the desktop's size on
 * the surface's WAL id, drawn by the CPU (the SDK's nbt/app/video_kd.hpp), every call that can
 * hang under a deadline that records the failure and ends the GUI; shown and hidden by
 * display::show() and restore(), as a LayerManager surface on NBT Evo. Whether it opens at all
 * is manager/display's (nbt/display/wal.hpp): any failure there leaves this start headless and
 * the next ones of this version too, unless the menu had been shown for a while (failedKd()). */
#include "nbt/gui/screen_window.hpp"

#if NBT_WAL_DISPLAY

#include "nbt/app/video_kd.hpp"
#include "nbt/core/system.hpp"
#include "nbt/log.h"
#include "nbt/time_limits.h"
#include "screen_gles.hpp"

#include <errno.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

const unsigned kProvenS = 10; // a menu shown for so long has a display that works

unsigned nowS() {
    const core::Result<uint64_t> now = core::monotonicMs();
    return now.get() ? static_cast<unsigned>(now.value() / 1000) + 1 : 0;
}

const char *testPath(const char *name) {
#ifdef NBT_TESTING
    return getenv(name);
#else
    (void)name;
    return NULL;
#endif
}

} // namespace

void ScreenWindow::failedKd(const char *why) const {
    // Manager #21, 0.60.6: one call that hung as an application had ended, with the menu shown
    // until then, and the unit had no menu any more until the next version.
    const unsigned now = nowS(), shown = kdShownAt_;
    if (shown && kdClosing_) { // it drew: a close that hangs says nothing of the next opening
        nbt_logf("car screen: the next start opens it again");
        return;
    }
    if (shown && now >= shown && now - shown >= kProvenS) {
        nbt_logf("car screen: it worked for %u s before; the next start opens it again",
                 now - shown);
        return;
    }
    display::gateFailed(why);
}

/* On the deadline's thread; the process ends after it (status 1), the launcher hides the
 * windows (display::restore()) and starts the GUI again. */
void ScreenWindow::overdueKd(void *self, const char *call, unsigned ms) {
    const ScreenWindow *window = static_cast<const ScreenWindow *>(self);
    char reason[128];
    const char *step = window->gles_ ? window->gles_->step() : "";
    snprintf(reason, sizeof(reason), "%s%s%s%s did not return within %u ms", call,
             *step ? " (" : "", step, *step ? ")" : "", ms);
    // First what the launcher looks for, in memory: the record and the log are on the disk.
    if (window->hung_) {
        window->hung_(window->hungContext_, *step ? step : call);
    }
    nbt_logf("car screen: %s; the GUI ends", reason);
    window->failedKd(reason);
}

app::KdWindowConfig kdConfig(int surface, app::KdDeadline *deadline, bool running) {
    const app::KdWindowConfig config = {app::kd::wal_id(surface),
                                        testPath("NBT_TEST_DISPLAY_LIBS"),
                                        testPath("NBT_TEST_WAL_DEVICE"),
                                        deadline,
                                        running ? NBT_DISPLAY_CALL_MS : NBT_WINDOW_OPEN_MS,
                                        NBT_DISPLAY_CALL_MS,
                                        0};
    return config;
}

// The same window drawn by GLES 2, for a unit that refuses a locked surface.
bool ScreenWindow::openGles(char *why, size_t size) {
    gles_.reset(new (std::nothrow) GlesMenu());
    if (!gles_) {
        snprintf(why, size, "no memory for the GLES menu renderer");
        return false;
    }
    if (!kd_->open(kdConfig(surface_, deadline_.get(), kdShown_), why, size,
                   app::KdWindow::kGles2)) {
        return false;
    }
    char unread[200]; // said by open(), which then misses them
    (void)gles_->readShaders(unread, sizeof(unread));
    deadline_->arm("loading the GLES menu shaders", NBT_DISPLAY_CALL_MS);
    const bool opened = gles_->open(kd_->api(), why, size);
    deadline_->disarm();
    return opened;
}

core::Status ScreenWindow::openKd(int width, int height, int surface, int density) {
    char why[200] = "";
    if (!display::gateAllows(why, sizeof(why))) {
        nbt_logf("car screen not used: %s", why);
        return core::Status::error(ENODEV, "car screen not used");
    }
    deadline_.reset(new (std::nothrow) app::KdDeadline());
    kd_.reset(new (std::nothrow) app::KdWindow());
    if (!deadline_ || !kd_ || !deadline_->start(overdueKd, this, 1)) {
        closeKd();
        return core::Status::error(ENOMEM, "no memory or thread for the car screen");
    }
    display::gateTrying();
    surface_ = surface;
    bool opened = kd_->open(kdConfig(surface, deadline_.get(), false), why, sizeof(why));
    if (!opened && kd_->lock_unavailable()) {
        opened = openGles(why, sizeof(why));
    }
    if (!opened) {
        nbt_logf("car screen: no window: %s", why);
        display::gateFailed(why);
        closeKd();
        return core::Status::error(ENODEV, "car screen window failed");
    }
    const int windowWidth = kd_->width(), windowHeight = kd_->height();
    if (windowWidth < width || windowHeight < height) {
        snprintf(why, sizeof(why), "desktop %dx%d smaller than %dx%d", windowWidth, windowHeight,
                 width, height);
        nbt_logf("car screen: %s", why);
        display::gateFailed(why);
        closeKd();
        return core::Status::error(ENODEV, "car screen too small");
    }
    // As a surface window on NBT Evo: the largest whole scale that keeps the frame at least
    // width x height, halved at density 2 (640x240 -> 1280x480 on a 1280x480 desktop).
    const int scale =
        windowWidth / width < windowHeight / height ? windowWidth / width : windowHeight / height;
    const int upscale = density >= 2 && scale % 2 == 0 ? scale / 2 : scale;
    frame_.width = static_cast<size_t>(windowWidth / upscale);
    frame_.height = static_cast<size_t>(windowHeight / upscale);
    frame_.stride = frame_.width * 4;
    frame_.bytes = frame_.stride * frame_.height;
    canvas_.reset(new (std::nothrow) unsigned char[frame_.bytes]);
    if (!canvas_) {
        closeKd();
        return core::Status::error(ENOMEM, "no memory for the window's frame");
    }
    memset(canvas_.get(), 0, frame_.bytes);
    frame_.pixels = canvas_.get();
    target_.width = static_cast<size_t>(windowWidth);
    target_.height = static_cast<size_t>(windowHeight);
    kdShown_ = false;
    display::walOpened(surface);
    char what[64];
    kd_->describe(what, sizeof(what));
    nbt_logf("car screen: WAL id 0x%x (%s), the frame %ux%u", kd_->wal_id(), what,
             static_cast<unsigned>(frame_.width), static_cast<unsigned>(frame_.height));
    return core::Status();
}

bool ScreenWindow::setOverlay(Overlay draw, void *context, const Area &area) {
    overlay_ = NULL;
    overlayContext_ = NULL;
    if (!draw) {
        return true;
    }
    const size_t bytes = area.width * area.height * 4;
    if (!kd_ || area.empty() || area.x > frame_.width || area.y > frame_.height ||
        area.width > frame_.width - area.x || area.height > frame_.height - area.y) {
        return false;
    }
    if (bytes > overlayBytes_) {
        overlaySaved_.reset(new (std::nothrow) unsigned char[bytes]);
        overlayBytes_ = overlaySaved_ ? bytes : 0;
        if (!overlaySaved_) {
            return false;
        }
    }
    overlay_ = draw;
    overlayContext_ = context;
    overlayArea_ = area;
    return true;
}

void ScreenWindow::overlayRows(bool save) {
    const size_t rowBytes = overlayArea_.width * 4;
    for (size_t row = 0; row < overlayArea_.height; ++row) {
        unsigned char *pixels =
            frame_.pixels + (overlayArea_.y + row) * frame_.stride + overlayArea_.x * 4;
        unsigned char *saved = overlaySaved_.get() + row * rowBytes;
        memcpy(save ? saved : pixels, save ? pixels : saved, rowBytes);
    }
}

// The same window again with a context of its own (afterApp()).
bool ScreenWindow::renewGles(char *why, size_t size) {
    afterApp_ = false;
    const int width = kd_->width(), height = kd_->height();
    const core::Result<uint64_t> from = core::monotonicMs();
    kdClosing_ = true; // a close that hangs says nothing of the next opening
    kd_->close();
    kdClosing_ = false;
    if (!openGles(why, size)) {
        return false;
    }
    if (kd_->width() != width || kd_->height() != height) {
        snprintf(why, size, "the window opened again is %dx%d, not %dx%d", kd_->width(),
                 kd_->height(), width, height);
        return false;
    }
    const core::Result<uint64_t> now = core::monotonicMs();
    nbt_logf(
        "car screen: opened again after an application (%llu ms)",
        static_cast<unsigned long long>(from.get() && now.get() ? now.value() - from.value() : 0));
    return true;
}

bool ScreenWindow::presentKd(char *why, size_t size) {
    if (!gles_) {
        return kd_->present(frame_.pixels, app::kd::kXrgb8888, static_cast<int>(frame_.width),
                            static_cast<int>(frame_.height), frame_.stride, why, size);
    }
    if (afterApp_ && !renewGles(why, size)) {
        return false;
    }
    deadline_->arm("drawing the GLES menu frame", NBT_DISPLAY_CALL_MS);
    const bool drawn = gles_->draw(frame_, kd_->width(), kd_->height(), why, size);
    deadline_->disarm();
    return drawn && kd_->swap_gles(why, size);
}

core::Status ScreenWindow::postKd(const Area *changed) {
    if (!afterApp_ && changed && changed->empty()) {
        return core::Status();
    }
    // Over a copy: what lies under the overlay goes back once presented.
    const bool over = overlay_ != NULL;
    if (over) {
        overlayRows(true);
        (void)overlay_(overlayContext_, frame_);
    }
    // A locked surface's pixels are undefined: the whole frame each time.
    char why[160] = "";
    bool presented = presentKd(why, sizeof(why));
    if (!presented && !gles_ && !kdShown_) {
        // Its first locked frame refused (0x300D on NBT_L15184A): GLES before giving up.
        nbt_logf("car screen: the first frame refused (%s); drawn by GLES instead", why);
        const int w = kd_->width(), h = kd_->height();
        kd_->close();
        presented = openGles(why, sizeof(why)) && kd_->width() == w && kd_->height() == h &&
                    presentKd(why, sizeof(why));
    }
    if (over) {
        overlayRows(false);
    }
    if (presented) {
        if (!kdShown_) {
            kdShown_ = true;
            kdShownAt_ = nowS();
            display::gateShown();
        }
        return core::Status();
    }
    nbt_logf("car screen: frame not shown: %s", why);
    failedKd(why);
    snprintf(failure_, sizeof(failure_), "%s", why);
    return core::Status::error(EIO, "car screen frame not shown");
}

void ScreenWindow::closeKd() {
    kdClosing_ = true;
    overlay_ = NULL;
    overlayContext_ = NULL;
    if (kd_) {
        kd_->close();
        kd_.reset();
        display::walClosed(surface_);
    }
    if (deadline_) {
        deadline_->stop();
        deadline_.reset();
    }
    gles_.reset(); // the EGL context owned its GL objects; after the deadline, which names its step
    kdShown_ = false;
    kdShownAt_ = 0;
    kdClosing_ = false;
}

} // namespace gui
} // namespace nbt

#endif // NBT_WAL_DISPLAY
