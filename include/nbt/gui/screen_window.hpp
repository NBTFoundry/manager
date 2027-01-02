// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_SCREEN_WINDOW_HPP
#define NBT_GUI_SCREEN_WINDOW_HPP

#include "nbt/core/status.hpp"
#include "nbt/display/wal.hpp"
#include "nbt/gui/frame.hpp"
#include "nbt/qnx_screen.h"

#include <memory>
#include <stddef.h>
#include <stdint.h>

namespace nbt {
#if NBT_WAL_DISPLAY
namespace app {
class KdDeadline;
class KdWindow;
} // namespace app
#endif
namespace gui {

#if NBT_WAL_DISPLAY
class GlesMenu;
#endif

class ScreenWindow {
public:
    ScreenWindow();
    ~ScreenWindow();
    ScreenWindow(const ScreenWindow &) = delete;
    ScreenWindow &operator=(const ScreenWindow &) = delete;

    /* frame() is width x height. A positive `surface` names the window for
     * LayerManager (see nbt/display/layer_manager.hpp): the window then fills
     * the panel as NBT-AAD's do, and so does the frame, at the largest whole
     * scale that keeps it at least width x height (the panel's size over that
     * scale: 720x270 on 1440x540 for 640x240; what does not divide is black
     * around it). With `density` 2 the frame is twice that where the
     * scale allows, the panel's own size on a car (the manager's menu, drawn
     * for it: nbt/ui/draw.hpp). LayerManager alone decides what such a window
     * shows, and only the manager GUI puts a surface on the panel
     * (display::Placement): setVisible() leaves its Screen visibility alone.
     * `buffers` 2: drawn into one while Screen shows the other (one when
     * Screen refuses two).
     * On a unit without QNX Screen (platform::Unit::screen) it opens no
     * window: frame() is width x height, post() and setVisible() show nothing
     * and succeed (headless()). There, on the original NBT, a surface window
     * without alpha is a KD window on the surface's WAL id instead, the size
     * of the desktop, scaled as above (screen_window_kd.cpp), unless
     * manager/display says otherwise (nbt/display/wal.hpp); headless when it
     * cannot open. */
    core::Status open(int width, int height, int surface = 0, bool alpha = false,
                      int panelWidth = 0, int panelHeight = 0, int density = 1, int buffers = 1);
    /* Shows the frame; `changed`, when given, is the part of it that differs
     * from the frame posted last (nothing to do when empty). */
    core::Status post(const Area *changed = NULL);
    /* Why the last post() that failed did; empty while none has. */
    const char *failure() const {
        return failure_;
    }
    core::Status setVisible(bool visible);
    void close();
    Frame &frame() {
        return frame_;
    }
    size_t targetWidth() const {
        return target_.width;
    }
    size_t targetHeight() const {
        return target_.height;
    }
    bool opened() const {
#if NBT_WAL_DISPLAY
        if (kd_) {
            return true;
        }
#endif
        return context_ != NULL || headless_;
    }
    /* Open without a window: this unit has no QNX Screen. */
    bool headless() const {
        return headless_;
    }
#if NBT_WAL_DISPLAY
    /* The original NBT's volume bar, which has no window of its own there (volume_osd.cpp):
     * `draw` puts it over each frame the KD window presents, inside `area`, whose pixels are put
     * back after; frame() never holds it. NULL: none. False without a KD window, or when the
     * area is not in the frame or finds no memory. */
    typedef bool (*Overlay)(void *context, Frame &frame);
    bool setOverlay(Overlay draw, void *context, const Area &area);
    /* A call of the display's that never returned, by its name: on the deadline's thread, this one
     * being stuck in it, as the last thing before the process ends. */
    typedef void (*Hung)(void *context, const char *call);
    void onHang(Hung hung, void *context) {
        hung_ = hung;
        hungContext_ = context;
    }
    /* The next frame follows an application that drew on the screen itself. A window drawn by
     * GLES is opened again for it: on NBT_L15184A a context from before the application took two
     * or three frames more, then a call never returned; a new one always worked (manager #21). */
    void afterApp() {
        afterApp_ = gles_ != NULL;
    }
#endif

private:
    core::Status postFrame(const Area *changed);
    core::Status openHeadless(int width, int height);
#if NBT_WAL_DISPLAY
    core::Status openKd(int width, int height, int surface, int density);
    core::Status postKd(const Area *changed);
    void closeKd();
    /* A call failed or never returned: recorded for this version, or the next start tries
     * again when this one has shown the menu for a while. On either thread. */
    void failedKd(const char *why) const;
    static void overdueKd(void *self, const char *call, unsigned ms);
    bool openGles(char *why, size_t size);
    bool renewGles(char *why, size_t size);
    bool presentKd(char *why, size_t size);
#endif
    core::Status openBuffers(int count);
    void copy(const Area &area, unsigned char *pixels);

    nbt_screen_context context_;
    nbt_screen_window window_;
    nbt_screen_buffer buffers_[2];
    unsigned char *pixels_[2];
    Area stale_[2]; // per buffer, the part of the frame it lacks
    int bufferCount_;
    std::unique_ptr<unsigned char[]> canvas_;
    Frame frame_;  // what callers draw: canvas_
    Frame target_; // the window's buffers: their size and stride
    size_t scale_, offsetX_, offsetY_;
    bool visible_;
    bool headless_;
    int surface_;
    char failure_[160] = "";
#if NBT_WAL_DISPLAY
    std::unique_ptr<app::KdWindow> kd_;
    std::unique_ptr<app::KdDeadline> deadline_;
    std::unique_ptr<GlesMenu> gles_;
    bool kdShown_;                    // a frame shown: manager/display's `trying` removed
    volatile unsigned kdShownAt_ = 0; // when first, in s; 0: not yet
    volatile bool kdClosing_ = false;
    bool afterApp_ = false;
    Hung hung_ = NULL;
    void *hungContext_ = NULL;
    Overlay overlay_ = NULL;
    void *overlayContext_ = NULL;
    Area overlayArea_ = Area();
    std::unique_ptr<unsigned char[]> overlaySaved_; // the frame's pixels under it
    size_t overlayBytes_ = 0;
    void overlayRows(bool save);
#endif
};

} // namespace gui
} // namespace nbt

#endif
