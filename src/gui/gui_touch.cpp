// SPDX-License-Identifier: MPL-2.0
/* The GUI session and the touch screen: routed to the manager or the visible
 * app that requested touch, given back to iDrive otherwise
 * (include/nbt/gui/touch_input.hpp, docs/controller-input.md). */
#include "nbt/display/layer_manager.hpp"
#include "nbt/gui/gui_session.hpp"
#include "nbt/gui/ui_renderer.hpp"
#include "nbt/log.h"
#include "nbt/process/touch_channel.hpp"

#include "nbt/touch/input.hpp"
#include <errno.h>
#include <stdlib.h>
#include <sys/socket.h>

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

void GuiSession::endTouch() {
    if (touchApp_.valid()) {
        forwardTouch(TouchSample());
        touchApp_.reset();
    }
    touchTarget_[0] = 0;
    touchResetPending_ = false;
    if (touchSocket_.own(false)) {
        nbt_logf("touch: back with iDrive");
    }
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
    const ssize_t n = send(touchApp_.get(), bytes, size, MSG_DONTWAIT);
    touchResetPending_ = n < 0;
    if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS && errno != EINTR) {
        touchApp_.reset();
        touchSocket_.own(false);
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

void GuiSession::serviceTouch() {
    const bool mine = !hidden_ && panel_.onPanel(display::kManagerSurface);
    connectAppTouch();
    const size_t panelWidth = screen_.targetWidth(), panelHeight = screen_.targetHeight();
    const Frame &frame = screen_.frame();
    touchSocket_.setPort(touchPort());
    const bool app = touchApp_.valid() && panel_.onPanel(display::kAppSurface);
    if (touchSocket_.own((mine || app) && panelWidth && panelHeight && frame.height)) {
        nbt_logf(!touchSocket_.owned() ? "touch: back with iDrive"
                 : app                 ? "touch: taken for the shown application"
                                       : "touch: taken while the manager is shown");
        touchFrames_ = TouchFrames();
        touchTracker_.reset();
    }
    if (!touchSocket_.owned()) {
        return;
    }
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
                applyTouch(
                    touchTracker_.feed(samples[i], nowMs_, ui_.screen == Apps ? kHoldMs : 0));
            } else if (touchApp_.valid() && !touchResetPending_) {
                forwardTouch(samples[i]);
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
        const Key key = gesture.steps > 0 ? KeyDown : KeyUp;
        for (int i = gesture.steps > 0 ? gesture.steps : -gesture.steps; i > 0; --i) {
            ui_.press(key);
        }
        return;
    }
    UiView now;
    if (!ui_.view(now).ok()) {
        return;
    }
    if (now.modal.shown) { // a dialog: a tap anywhere is its one answer
        if (gesture.kind == TouchGesture::Tap && now.modal.itemCount) {
            nbt_logf("touch: tap, the dialog's answer");
            ui_.press(KeySelect);
            ui_.release(KeySelect);
        }
        return;
    }
    const Frame &frame = screen_.frame();
    const int item = UiRenderer::itemAt(
        static_cast<int>(static_cast<size_t>(gesture.x) * frame.width / screen_.targetWidth()),
        static_cast<int>(static_cast<size_t>(gesture.y) * frame.height / screen_.targetHeight()));
    if (item < 0) {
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
