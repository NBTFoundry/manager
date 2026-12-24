// SPDX-License-Identifier: MPL-2.0
/* The GUI session and the touch screen: the manager's own while its screen or
 * an application is on the panel, passed on to an application that requested
 * touch, given back to iDrive otherwise
 * (include/nbt/gui/touch_input.hpp, docs/controller-input.md). */
#include "nbt/display/layer_manager.hpp"
#include "nbt/gui/gui_session.hpp"
#include "nbt/gui/ui_renderer.hpp"
#include "nbt/log.h"
#include "nbt/process/touch_channel.hpp"

#include "nbt/touch/input.hpp"
#include <errno.h>
#include <stdlib.h>

namespace nbt {
namespace gui {
namespace {

uint16_t touchPort() {
#ifdef NBT_TESTING
    const char *port = getenv("NBT_TEST_TOUCH_PORT");
    return port ? static_cast<uint16_t>(atoi(port)) : 0;
#elif defined(__QNXNTO__)
    return kTouchPort;
#else
    return 0;
#endif
}

} // namespace

/* The shown application's touch ends; iDrive gets none meanwhile (endTouch). */
void GuiSession::endAppTouch() {
    if (touchApp_.valid()) {
        forwardTouch(TouchSample());
        touchApp_.reset();
    }
    touchTarget_[0] = 0;
    touchResetPending_ = false;
}

void GuiSession::endTouch() {
    endAppTouch();
    (void)touchSocket_.own(false);
    setTouchOwner(TouchIdrive);
}

void GuiSession::setTouchOwner(TouchOwner owner) {
    if (owner == touchOwner_) {
        return;
    }
    touchOwner_ = owner;
    nbt_logf(owner == TouchIdrive    ? "touch: back with iDrive"
             : owner == TouchManager ? "touch: taken while the manager is shown"
             : owner == TouchApp     ? "touch: taken for the shown application"
                                     : "touch: kept from iDrive");
    touchFrames_ = TouchFrames();
    touchTracker_.reset();
}

void GuiSession::forwardTouch(const TouchSample &sample) {
    touch::Frame frame = touch::Frame();
    frame.sequence = ++touchSequence_;
    frame.width = static_cast<uint16_t>(screen_.targetWidth());
    frame.height = static_cast<uint16_t>(screen_.targetHeight());
    frame.count = static_cast<uint8_t>(sample.count);
    for (unsigned i = 0; i < frame.count; ++i) {
        const TouchContact &c = sample.contacts[i];
        frame.contacts[i] = touch::Contact{c.id, c.state, c.x, c.y};
    }
    uint8_t bytes[touch::kMaxBytes];
    const size_t size = touch::encode(frame, bytes);
    if (!size) {
        touchResetPending_ = true;
        return;
    }
    touchResetPending_ = !process::sendTouch(touchApp_.get(), bytes, size);
    if (touchResetPending_ && errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS &&
        errno != EINTR) {
        touchApp_.reset(); // its end is gone: the touches stay kept from iDrive
    }
}

/* The shown application's touch channel, tried until it is there: ten times
 * a second at first, then each second (an application without `touch` has
 * none). Car, 0.10.0: tried once at the hand-over, some 40 ms before the host
 * had made it, so the application's taps went to iDrive under it. */
void GuiSession::connectAppTouch() {
    if (touchApp_.valid() || !touchTarget_[0] || nowMs_ < touchConnectMs_) {
        return;
    }
    touchConnectMs_ = nowMs_ + (nowMs_ - touchSinceMs_ < 10000u ? 100u : 1000u);
    touchApp_ = process::connectTouch(config_.root, touchTarget_);
    touchResetPending_ = touchApp_.valid();
}

/* iDrive works on, unseen, under an application: a finger that reached it there
 * left the application for iDrive's menu (Snes9x on NBT EVO, 0.55.0). So the
 * port is taken for every application, from its start until iDrive has the
 * screen; one without a touch channel has its touches dropped. The manager
 * takes the port only once it is on the panel (Android Auto may be there), and
 * keeps it while its screen and the application's are swapped. */
void GuiSession::serviceTouch() {
    const bool mine = !hidden_ && panel_.onPanel(display::kManagerSurface);
    const bool covered =
        panel_.active(display::kAppSurface) ||
        (touchSocket_.owned() && !hidden_ && panel_.active(display::kManagerSurface));
    connectAppTouch();
    const size_t panelWidth = screen_.targetWidth(), panelHeight = screen_.targetHeight();
    const Frame &frame = screen_.frame();
    touchSocket_.setPort(touchPort());
    const bool app = touchApp_.valid() && panel_.onPanel(display::kAppSurface);
    (void)touchSocket_.own((mine || covered) && panelWidth && panelHeight && frame.height);
    setTouchOwner(!touchSocket_.owned() ? TouchIdrive
                  : mine                ? TouchManager
                  : app                 ? TouchApp
                                        : TouchKept);
    if (!touchSocket_.owned()) {
        return;
    }
    touchSocket_.keepOnly(touchOwner_ == TouchKept);
    // A row's height on the panel per step; a tap forgives a twentieth of the
    // panel's height; a quarter of its width to the right is BACK.
    touchTracker_.configure(
        static_cast<int>(static_cast<size_t>(UiRenderer::rowHeight()) * panelHeight / frame.height),
        static_cast<int>(panelHeight / 20), static_cast<int>(panelWidth / 4));
    if (app && touchResetPending_) {
        forwardTouch(TouchSample());
    }
    uint8_t datagram[512];
    size_t size = 0;
    for (unsigned n = 0; n < 32 && (size = touchSocket_.receive(datagram, sizeof(datagram))); ++n) {
        TouchSample samples[4];
        const int count = touchFrames_.feed(datagram, size, samples, 4);
        for (int i = 0; i < count; ++i) {
            if (mine) {
                const bool wasHolding = ui_.holding && ui_.holdKey == KeySelect;
                const TouchGesture gesture = touchTracker_.feed(
                    samples[i], nowMs_, ui_.screen == Apps && ui_.appCount >= 2 ? kHoldMs : 0);
                if (wasHolding && gesture.kind != TouchGesture::None) {
                    ui_.holding = 0;
                }
                applyTouch(gesture);
            } else if (app && touchApp_.valid() && !touchResetPending_) {
                forwardTouch(samples[i]);
            }
        }
    }
    if (mine) {
        int hx = 0, hy = 0;
        uint64_t elapsed = 0;
        const bool canHold = ui_.screen == Apps && ui_.appCount >= 2 && !ui_.appMenu.picked() &&
                             !ui_.inputBusy() && !ui_.stopping;
        const TouchGesture held = touchTracker_.poll(nowMs_, canHold ? kHoldMs : 0);
        if (held.kind == TouchGesture::Hold) {
            ui_.holding = 0;
            applyTouch(held);
        } else if (canHold && touchTracker_.holding(hx, hy, nowMs_, elapsed) &&
                   elapsed >= kHoldLineMs) {
            const int item = UiRenderer::itemAt(
                static_cast<int>(static_cast<size_t>(hx) * frame.width / panelWidth),
                static_cast<int>(static_cast<size_t>(hy) * frame.height / panelHeight));
            if (item >= 0 && static_cast<size_t>(item) < ui_.appCount && !ui_.holding) {
                ui_.focus = static_cast<size_t>(item);
                ui_.holding = 1;
                ui_.holdKey = KeySelect;
                ui_.holdIndex = ui_.appMenu.appAt(ui_.focus, ui_.appCount);
                ui_.holdMs = nowMs_ >= elapsed ? nowMs_ - elapsed : nowMs_;
                ui_.holdFired = 0;
            }
        }
    }
}

void GuiSession::applyTouch(const TouchGesture &gesture) {
    if (gesture.kind == TouchGesture::None) {
        return;
    }
    deadlineMs_ = nowMs_ + kIdleMs;
    if (gesture.kind == TouchGesture::Back) {
        nbt_logf("touch: swipe, back");
        ui_.press(KeyBack);
        return;
    }
    if (gesture.kind == TouchGesture::Step) {
        const bool flipped = (ui_.screen == Review && !ui_.inBatch()) ||
                             (ui_.screen == Result && ui_.resultCanLaunch());
        const Key key = (gesture.steps > 0) != flipped ? KeyDown : KeyUp;
        for (int i = gesture.steps > 0 ? gesture.steps : -gesture.steps; i > 0; --i) {
            ui_.press(key);
        }
        return;
    }
    UiView now;
    if (!ui_.view(now).ok()) {
        return;
    }
    const Frame &frame = screen_.frame();
    const int fx =
        static_cast<int>(static_cast<size_t>(gesture.x) * frame.width / screen_.targetWidth());
    const int fy =
        static_cast<int>(static_cast<size_t>(gesture.y) * frame.height / screen_.targetHeight());
    if (now.modal.shown || now.confirmCard) {
        if (gesture.kind != TouchGesture::Tap) {
            return;
        }
        size_t idx = 0;
        const UiRenderer::DialogHit dh = UiRenderer::dialogAt(fx, fy, idx);
        if (dh == UiRenderer::DialogOutside) {
            nbt_logf("touch: tap outside dialog, back");
            ui_.press(KeyBack);
            return;
        }
        if (dh == UiRenderer::DialogItem) {
            const size_t limit = now.modal.shown ? now.modal.itemCount : now.itemCount;
            if (idx < limit) {
                for (size_t turns = 0; turns < kItems; ++turns) {
                    const size_t cur = now.modal.shown ? now.modal.focus : now.focus;
                    if (cur == idx) {
                        break;
                    }
                    ui_.press(cur < idx ? KeyDown : KeyUp);
                    if (!ui_.view(now).ok()) {
                        return;
                    }
                }
                nbt_logf("touch: tap, dialog item %u", static_cast<unsigned>(idx + 1));
                ui_.press(KeySelect);
                ui_.release(KeySelect);
            }
        }
        return;
    }
    const int item = UiRenderer::itemAt(fx, fy);
    if (item < 0) {
        if (gesture.kind == TouchGesture::Tap && ui_.screen == Apps && !ui_.appMenu.picked() &&
            ui_.focus < ui_.appCount &&
            UiRenderer::inAppsStatusBand(fx, fy, static_cast<int>(frame.height))) {
            nbt_logf("touch: tap, status bar option");
            ui_.press(KeyOption);
            ui_.release(KeyOption);
        }
        return;
    }
    if (ui_.screen == Apps &&
        ui_.appMenu.tap(ui_, static_cast<size_t>(item), gesture.kind == TouchGesture::Hold)) {
        nbt_logf("touch: %s, item %d", gesture.kind == TouchGesture::Hold ? "hold" : "tap",
                 item + 1);
        return;
    }
    if (gesture.kind == TouchGesture::Hold) {
        return;
    }
    // As the controller would: turn to the item, then push. Every screen keeps
    // its own focus, and the keys are what they all understand.
    for (size_t turns = 0; turns < kItems && now.focus != static_cast<size_t>(item); ++turns) {
        const size_t before = now.focus;
        ui_.press(now.focus < static_cast<size_t>(item) ? KeyDown : KeyUp);
        if (!ui_.view(now).ok() || now.focus == before) {
            return; // the focus does not move there
        }
    }
    nbt_logf("touch: tap, item %d", item + 1);
    ui_.press(KeySelect);
    ui_.release(KeySelect);
}

} // namespace gui
} // namespace nbt
