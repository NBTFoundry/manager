// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/held_touch.hpp"

#include "nbt/core/unique_fd.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/gui/touch_input.hpp"
#include "nbt/log.h"
#include "nbt/process/touch_channel.hpp"
#include "nbt/touch/input.hpp"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>

namespace nbt {
namespace process {
namespace {

uint16_t touchPort() {
#ifdef NBT_TESTING
    const char *port = getenv("NBT_TEST_TOUCH_PORT");
    return port ? static_cast<uint16_t>(atoi(port)) : 0;
#elif defined(__QNXNTO__)
    return gui::kTouchPort;
#else
    return 0;
#endif
}

// The panel's size, which frames carry; NBT_TEST_PANEL=<w>x<h> in host tests.
bool panel(int &width, int &height) {
#ifdef NBT_TESTING
    const char *size = getenv("NBT_TEST_PANEL");
    if (size && sscanf(size, "%dx%d", &width, &height) == 2) {
        return width > 0 && height > 0;
    }
#endif
    return display::panelSize(width, height);
}

void napMs(long ms) {
    const struct timespec pause = {0, ms * 1000000L};
    nanosleep(&pause, NULL);
}

uint16_t clampTo(uint16_t value, int size) {
    return value < size ? value : static_cast<uint16_t>(size - 1);
}

} // namespace

HeldTouch::HeldTouch() : thread_(), running_(false), owned_(0), stopping_(0) {
    root_[0] = app_[0] = 0;
}

HeldTouch::~HeldTouch() {
    stop();
}

bool HeldTouch::start(const char *root, const char *app) {
    stop();
    if (!root || !app || snprintf(root_, sizeof(root_), "%s", root) >= int(sizeof(root_)) ||
        snprintf(app_, sizeof(app_), "%s", app) >= int(sizeof(app_))) {
        return false;
    }
    owned_ = 0;
    stopping_ = 0;
    running_ = pthread_create(&thread_, NULL, &HeldTouch::entry, this) == 0;
    if (!running_) {
        nbt_logf("host %s: no touch for its held screen (errno %d)", app_, errno);
    }
    return running_;
}

void HeldTouch::setOwned(bool owned) {
    owned_ = owned ? 1 : 0;
}

void HeldTouch::stop() {
    if (!running_) {
        return;
    }
    stopping_ = 1;
    pthread_join(thread_, NULL);
    running_ = false;
}

void *HeldTouch::entry(void *self) {
    static_cast<HeldTouch *>(self)->run();
    return NULL;
}

void HeldTouch::run() {
    gui::TouchSocket socket;
    socket.setPort(touchPort());
    gui::TouchFrames frames;
    core::UniqueFd channel;
    uint32_t sequence = 0;
    int width = 0, height = 0;
    bool cancelDue = false;
    unsigned turns = 0;
    while (!stopping_) {
        ++turns;
        const bool want = owned_ != 0;
        if (want && !width && !panel(width, height)) {
            width = height = 0;
            if (turns % 100 == 1) { /* each 5 s, not each turn */
                nbt_logf("host %s: panel size unknown: touch left to iDrive", app_);
            }
        }
        if (socket.own(want && width > 0)) {
            nbt_logf(socket.owned() ? "host %s: touch taken for its held screen"
                                    : "host %s: touch back with iDrive",
                     app_);
            frames = gui::TouchFrames();
            cancelDue = true; // a new owner, or the screen left: nothing held over
        }
        if (want && !channel.valid() && turns % 4 == 1) {
            channel = connectTouch(root_, app_); // made by the host before the start
        }
        if (cancelDue && channel.valid() && width > 0) {
            touch::Frame frame = touch::Frame();
            frame.sequence = ++sequence;
            frame.width = static_cast<uint16_t>(width);
            frame.height = static_cast<uint16_t>(height);
            uint8_t bytes[touch::kMaxBytes];
            const size_t size = touch::encode(frame, bytes);
            cancelDue = !size || send(channel.get(), bytes, size, MSG_DONTWAIT) < 0;
        }
        if (!socket.owned()) {
            napMs(50);
            continue;
        }
        struct pollfd ready = {socket.fd(), POLLIN, 0};
        if (poll(&ready, 1, 100) <= 0) {
            continue;
        }
        uint8_t datagram[512];
        size_t got = 0;
        for (unsigned n = 0; n < 32 && (got = socket.receive(datagram, sizeof(datagram))); ++n) {
            gui::TouchSample samples[4];
            const int count = frames.feed(datagram, got, samples, 4);
            for (int i = 0; i < count && channel.valid(); ++i) {
                touch::Frame frame = touch::Frame();
                frame.sequence = ++sequence;
                frame.width = static_cast<uint16_t>(width);
                frame.height = static_cast<uint16_t>(height);
                frame.count = static_cast<uint8_t>(samples[i].count);
                for (unsigned c = 0; c < frame.count; ++c) {
                    const gui::TouchContact &contact = samples[i].contacts[c];
                    frame.contacts[c] =
                        touch::Contact{contact.id, contact.state, clampTo(contact.x, width),
                                       clampTo(contact.y, height)};
                }
                uint8_t bytes[touch::kMaxBytes];
                const size_t size = touch::encode(frame, bytes);
                // A sample that cannot be sent leaves a gap in the sequence: the
                // application cancels the gesture it was in.
                if (size && send(channel.get(), bytes, size, MSG_DONTWAIT) < 0 && errno != EAGAIN &&
                    errno != EWOULDBLOCK && errno != ENOBUFS && errno != EINTR) {
                    channel.reset(); // its end is gone: connected again next time
                }
            }
        }
    }
    socket.own(false);
}

} // namespace process
} // namespace nbt
