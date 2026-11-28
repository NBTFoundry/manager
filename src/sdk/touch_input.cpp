// SPDX-License-Identifier: MPL-2.0
#include "nbt/touch/input.hpp"
#include <errno.h>
#include <sys/socket.h>
namespace nbt {
namespace touch {
namespace {
void put16(uint8_t *p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}
uint16_t get16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
bool valid(const Frame &f) {
    if (!f.width || !f.height || f.count > kContacts) {
        return false;
    }
    unsigned seen = 0;
    for (unsigned i = 0; i < f.count; ++i) {
        const Contact &c = f.contacts[i];
        if (c.id >= kContacts || c.state < Down || c.state > Up || (seen & (1u << c.id)) ||
            c.x >= f.width || c.y >= f.height) {
            return false;
        }
        seen |= 1u << c.id;
    }
    return true;
}
} // namespace
size_t encode(const Frame &f, uint8_t out[kMaxBytes]) {
    if (!out || !valid(f)) {
        return 0;
    }
    out[0] = 'T';
    out[1] = 1;
    out[2] = f.count;
    out[3] = 0;
    put16(out + 4, static_cast<uint16_t>(f.sequence));
    put16(out + 6, static_cast<uint16_t>(f.sequence >> 16));
    put16(out + 8, f.width);
    put16(out + 10, f.height);
    for (unsigned i = 0; i < f.count; ++i) {
        uint8_t *p = out + 12 + 6 * i;
        const Contact &c = f.contacts[i];
        p[0] = c.id;
        p[1] = c.state;
        put16(p + 2, c.x);
        put16(p + 4, c.y);
    }
    return 12u + 6u * f.count;
}
bool decode(const uint8_t *p, size_t size, Frame &out) {
    if (!p || size < 12 || p[0] != 'T' || p[1] != 1 || p[2] > kContacts || p[3] ||
        size != 12u + 6u * p[2]) {
        return false;
    }
    Frame f = Frame();
    f.count = p[2];
    f.sequence = get16(p + 4) | (static_cast<uint32_t>(get16(p + 6)) << 16);
    f.width = get16(p + 8);
    f.height = get16(p + 10);
    for (unsigned i = 0; i < f.count; ++i) {
        const uint8_t *c = p + 12 + 6 * i;
        f.contacts[i] = Contact{c[0], c[1], get16(c + 2), get16(c + 4)};
    }
    if (!valid(f)) {
        return false;
    }
    out = f;
    return true;
}

Pointer::Pointer() : sequence_(0), finger_(-1), x_(0), y_(0) {
}
void Pointer::cancel(Delivery deliver, void *context) {
    if (finger_ >= 0) {
        finger_ = -1;
        deliver(context, Event{Cancel, x_, y_});
    }
}
void Pointer::feed(const Frame &f, int width, int height, Delivery deliver, void *context) {
    if (!deliver) {
        return;
    }
    if (width <= 0 || height <= 0 || !valid(f)) {
        cancel(deliver, context);
        return;
    }
    if (f.sequence != sequence_ + 1u) {
        cancel(deliver, context);
    }
    sequence_ = f.sequence;
    for (unsigned i = 0; i < f.count; ++i) {
        const Contact &c = f.contacts[i];
        if (finger_ < 0 ? c.state != Down : c.id != finger_) {
            continue;
        }
        if (c.state == Down) {
            cancel(deliver, context);
        }
        finger_ = c.state == Up ? -1 : c.id;
        x_ = static_cast<int>(static_cast<int64_t>(c.x) * width / f.width);
        y_ = static_cast<int>(static_cast<int64_t>(c.y) * height / f.height);
        deliver(context, Event{static_cast<Phase>(c.state), x_, y_});
        return;
    }
    cancel(deliver, context);
}
void Pointer::poll(int fd, int width, int height, Delivery deliver, void *context) {
    if (!deliver) {
        return;
    }
    if (fd < 0) {
        cancel(deliver, context);
        return;
    }
    uint8_t bytes[kMaxBytes + 1];
    Frame frame;
    for (unsigned n = 0; n < 64; ++n) {
        const ssize_t size = recv(fd, bytes, sizeof(bytes), MSG_DONTWAIT);
        if (size < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                cancel(deliver, context);
            }
            break;
        }
        if (decode(bytes, static_cast<size_t>(size), frame)) {
            feed(frame, width, height, deliver, context);
        } else {
            cancel(deliver, context);
        }
    }
}
} // namespace touch
} // namespace nbt
