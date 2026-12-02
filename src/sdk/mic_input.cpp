// SPDX-License-Identifier: MPL-2.0
#include "nbt/mic/input.hpp"
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
namespace nbt {
namespace mic {
Input::Input()
    : next_(0), lost_(0), rate_(0), reason_(NBT_MIC_OFF_NOT_ASKED), on_(false), sequenced_(false) {
}
bool Input::request(int fd, bool on) {
    uint8_t bytes[NBT_MIC_WIRE_REQUEST_SIZE];
    if (fd < 0 || nbt_mic_wire_request_encode(on ? 1 : 0, bytes, sizeof(bytes)) < 0) {
        return false;
    }
    ssize_t n;
    do {
        n = send(fd, bytes, sizeof(bytes), MSG_DONTWAIT);
    } while (n < 0 && errno == EINTR);
    return n == static_cast<ssize_t>(sizeof(bytes));
}
bool Input::feed(const uint8_t *data, size_t size, int16_t *samples, size_t max, size_t *count) {
    nbt_mic_wire_header h;
    if (count) {
        *count = 0;
    }
    if (nbt_mic_wire_decode(data, size, &h)) {
        return false;
    }
    if (sequenced_ && h.sequence != next_) {
        lost_ += h.sequence - next_;
    }
    sequenced_ = true;
    next_ = h.sequence + 1;
    on_ = h.on != 0;
    rate_ = h.rate;
    reason_ = h.reason;
    size_t n = h.samples < max ? h.samples : max;
    if (samples && n) {
        memcpy(samples, data + NBT_MIC_WIRE_HEADER_SIZE, 2u * n); // any alignment in data
    } else {
        n = 0;
    }
    if (count) {
        *count = n;
    }
    return true;
}
bool Input::poll(int fd, Delivery deliver, void *context) {
    uint8_t bytes[NBT_MIC_WIRE_MAX + 1];
    int16_t samples[NBT_MIC_WIRE_SAMPLES_MAX];
    for (;;) {
        const ssize_t n = recv(fd, bytes, sizeof(bytes), MSG_DONTWAIT);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return true;
        }
        if (n <= 0) {
            on_ = false;
            rate_ = 0;
            reason_ = NBT_MIC_OFF_UNAVAILABLE;
            return false;
        }
        size_t count = 0;
        if (feed(bytes, static_cast<size_t>(n), samples, NBT_MIC_WIRE_SAMPLES_MAX, &count) &&
            count && deliver) {
            deliver(context, samples, count, rate_);
        }
    }
}
} // namespace mic
} // namespace nbt
