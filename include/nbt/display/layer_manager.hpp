// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_LAYER_MANAGER_HPP
#define NBT_DISPLAY_LAYER_MANAGER_HPP

#include "nbt/core/status.hpp"

#include <stddef.h>

namespace nbt {
namespace display {

/* GENIVI LayerManagerService composes this head unit's panel: a Screen window
 * is drawn only once it is bound to a numbered LayerManager surface, which
 * LayerManager creates from the window's id string on its first post. The
 * iDrive HMI is surface 256 (0 on the EntryNav2: NBT_HMI_SURFACE), alone on layer 0x80000000. These
 * calls run /opt/sys/bin/LayerManagerControl as NBT-AAD does (docs/head-unit-interfaces.md). */

/* The manager GUI's surface, and the one surface for the application it shows
 * (NBT_SURFACE, held by one application host at a time): unused by the
 * firmware (1280 is CarPlay's). */
static const int kManagerSurface = 1290;
static const int kAppSurface = 1291;
static const int kVolumeSurface = 1292;
/* The manager's own or its applications', not iDrive's or another program's. */
inline bool managersSurface(long id) {
    return id == kManagerSurface || id == kAppSurface || id == kVolumeSurface;
}

/* The panel of the one application that holds iDrive and has the manager
 * compose its surfaces (capability `panel`, bridge 1.17; NBT_PANEL, held by
 * one application host at a time): its picture, an overlay drawn over the
 * picture, and a surface over both while iDrive's favourites bar is previewed.
 * Also unused by the firmware. */
static const int kPanelOverlay = 1281;
static const int kPanelPicture = 1282;
static const int kPanelBar = 1283;

/* Runs LayerManagerControl with `args` (NULL-terminated, at most 9), keeping up
 * to size - 1 bytes of its output. Returns its exit status; 256 when it answered
 * (closed its output) and had not ended a second later: its output is its answer,
 * its status unknown; or -1 with errno: ETIMEDOUT no answer within 3 s (it is
 * ended), EAGAIN eight earlier calls have not ended, EIO it ended on a signal,
 * else why it could not be started. */
int control(const char *const args[], char *output, size_t size);

/* Called at least every 250 ms while control() waits, for the tool's answer (up
 * to 3 s a call) and for its end (1 s more), so a caller keeps its heartbeats
 * while LayerManager is slow. dev79, 33 s after a boot: LayerManager answered no
 * call for 28 s, and the GUI, blocked past the launcher's 3 s heartbeat limit,
 * was stopped and restarted three times. Only the tool's start itself (spawn())
 * cannot be waited on this way. */
typedef void (*WaitHook)(void *context);
void setWaitHook(WaitHook hook, void *context);
/* Ends and collects the calls that had not ended when control() stopped waiting
 * for them: before a process that made such calls closes. */
void endTools();

/* True once LayerManager has made `surface` and bound a window to it. */
bool surfaceBound(int surface);
/* The same as an answer: 1 a window is bound, 0 LayerManager says none is, -1
 * it gave no answer (not started, or none in time): nothing is known then. */
int surfaceWindow(int surface);
/* The native surface of the window bound to `surface` (a new window gets a
 * new one), or -1 when none is; `answered`, when given: whether LayerManager
 * said so (false: it could not be asked or gave no answer in time). */
long long nativeSurface(int surface, bool *answered = NULL);

/* The size of screen 0 as LayerManager reports it. */
bool panelSize(int &width, int &height);

/* 1 when `surface` is in layer 0x80000000's render order, 0 when it is not,
 * -1 when LayerManager gave no order. */
int holds(int surface);

/* Puts `surface` alone on layer 0x80000000 in place of the HMI's surface 256,
 * or of the manager's other surface (the manager and an application swap
 * without iDrive in between), its source and destination both the whole panel,
 * as NBT-AAD shows its surfaces: the window must be panel-sized. Refuses with
 * EBUSY unless 256 or one of the manager's surfaces is alone on the layer:
 * Android Auto, CarPlay's pill or anything else there keeps the panel.
 * `replaced`, if given, receives the surface it took the panel from.
 * When `overlay > 0`, places `overlay` above `surface` in the render order. */
core::Status show(int surface, int *replaced = NULL, int overlay = 0);

/* Configures `overlay` for the full panel and places it above `mainSurface`
 * in layer 0x80000000's render order. False restores `mainSurface` alone. */
bool attachOverlay(int overlay, int mainSurface);

/* Puts the HMI back as NBT-AAD does (render order 256, surface 256 visible)
 * and hides the manager's surfaces, when the layer holds nothing but them and
 * 256, or nothing at all (a surface goes when its window closes). Anything
 * else on the layer (Android Auto) keeps it. True if it restored. */
bool restore();

/* The render order of layer 0x80000000, first drawn on top: how many surfaces
 * (at most `max` kept in `ids`), or -1 when LayerManager gave none. */
int renderOrder(long *ids, int max);

/* The panel's bar surface (kPanelBar) shown or hidden, for capability
 * `capture` (bridge 1.22): its source and destination the whole panel first
 * whenever a new window is bound to it (`*native`, the window they were set
 * for, kept by the caller; 0 at first). 0 done, -1 no window on the bar or no
 * panel size, 1 LayerManager refused. */
int panelBar(bool visible, long long *native);
/* LayerManager's copy of iDrive's surface 256 written to `path` (a BMP). */
bool dumpHmi(const char *path);

/* Composes the panel surfaces as the focus-hold request of the application
 * they are granted to says (docs/app-bridge.md, "Panel"):
 *   kShown    overlay, picture; surface 256 hidden
 *   kPeek     overlay, bar, picture, then 256 visible behind them, the
 *             source of the favourites bar
 *   kHidden   256 back, alone if only the panel was there; the panel hidden
 * The overlay and the bar go in the order once a window is bound to them; the
 * overlay is made visible once (transparent until drawn on), the bar's
 * visibility is the application's. One instance per application run: it
 * remembers what is bound and set for the picture's current window. */
class PanelComposer {
public:
    enum View { kHidden = 0, kShown = 1, kPeek = 2 };
    enum Result {
        kDone = 0, // the layer shows `view`
        kWaiting,  // no window on the picture yet, or LayerManager gave nothing
        kBusy,     // the manager's own surfaces are on the layer: they keep it
        kRefused   // LayerManager did not take the order
    };
    PanelComposer();
    Result apply(View view);
    /* True once something was composed: kHidden has something to undo. */
    bool composed() const {
        return composed_;
    }

private:
    bool known(int index, int surface);
    Result hide(const long *ids, int count);

    int width_, height_;
    long long picture_; // the picture's native surface its regions were set for
    bool bound_[2], pictureVisible_, extras_, overlayRefused_, barRefused_, composed_;
};

} // namespace display
} // namespace nbt

#endif
