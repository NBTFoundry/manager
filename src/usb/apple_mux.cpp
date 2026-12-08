// SPDX-License-Identifier: MPL-2.0
#include "nbt/usb/apple_mux.hpp"
#include <algorithm>
#include <string.h>
namespace nbt {
namespace usb {
namespace {
// kChunk: more than a whole channel frame (4108 bytes), so none is cut in two.
const size_t kLimit = 65536, kChunk = 8192;
const uint16_t kSource = 49152;
uint32_t get32(const uint8_t *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
uint16_t get16(const uint8_t *p) {
    return uint16_t((unsigned(p[0]) << 8) | p[1]);
}
void put32(uint8_t *p, uint32_t n) {
    p[0] = uint8_t(n >> 24);
    p[1] = uint8_t(n >> 16);
    p[2] = uint8_t(n >> 8);
    p[3] = uint8_t(n);
}
void put16(uint8_t *p, uint16_t n) {
    p[0] = uint8_t(n >> 8);
    p[1] = uint8_t(n);
}
} // namespace
AppleMux::AppleMux()
    : state_(Version), version_(1), muxTx_(0), muxRx_(65535), source_(kSource), tx_(0),
      acknowledged_(0), rx_(0), window_(0) {
}
void AppleMux::start() {
    state_ = Version;
    version_ = 1;
    muxTx_ = 0;
    muxRx_ = 65535;
    source_ = kSource;
    tx_ = acknowledged_ = rx_ = window_ = 0;
    pending_.clear();
    output_.clear();
    input_.clear();
    uint8_t version[12] = {};
    put32(version, 2);
    (void)enqueue(0, version, sizeof(version));
}
bool AppleMux::enqueue(uint32_t protocol, const uint8_t *data, size_t size) {
    const size_t header = version_ == 2 ? 16 : 8;
    if (size > kLimit - header || output_.size() > kLimit - header - size) {
        return false;
    }
    const size_t at = output_.size();
    output_.resize(at + header + size, 0);
    uint8_t *out = &output_[at];
    put32(out, protocol);
    put32(out + 4, uint32_t(header + size));
    if (version_ == 2) {
        put32(out + 8, 0xfeedface);
        put16(out + 12, muxTx_++);
        put16(out + 14, muxRx_);
    }
    if (size) {
        memcpy(out + header, data, size);
    }
    return true;
}
size_t AppleMux::outputSize() const {
    return output_.size() >= 8 ? get32(&output_[4]) : 0;
}
void AppleMux::sent() {
    const size_t size = outputSize();
    output_.erase(output_.begin(), output_.begin() + static_cast<ptrdiff_t>(size));
}
bool AppleMux::tcp(uint8_t flags, const uint8_t *data, size_t size) {
    if (size > kChunk) {
        return false;
    }
    uint8_t segment[20 + kChunk] = {};
    put16(segment, source_);
    put16(segment + 2, kPort);
    put32(segment + 4, tx_);
    put32(segment + 8, rx_);
    segment[12] = 0x50;
    segment[13] = flags;
    // usbmux uses a fixed eight-bit window scale, including the SYN.
    put16(segment + 14, uint16_t((kLimit - input_.size()) >> 8));
    if (size) {
        memcpy(segment + 20, data, size);
    }
    return enqueue(6, segment, 20 + size);
}
bool AppleMux::ingest(const uint8_t *data, size_t size) {
    while (size) {
        const size_t need = pending_.size() < 8 ? 8 : get32(&pending_[4]);
        if (need < 8 || need > kLimit || pending_.size() > need) {
            return false;
        }
        const size_t take = std::min(size, need - pending_.size());
        pending_.insert(pending_.end(), data, data + take);
        data += take;
        size -= take;
        if (pending_.size() >= 8 && (get32(&pending_[4]) < 8 || get32(&pending_[4]) > kLimit)) {
            return false;
        }
        if (pending_.size() >= 8 && pending_.size() == get32(&pending_[4])) {
            if (!packet(&pending_[0], pending_.size())) {
                return false;
            }
            pending_.clear();
        }
    }
    return true;
}
bool AppleMux::packet(const uint8_t *data, size_t size) {
    const uint32_t protocol = get32(data);
    const size_t header = version_ == 2 ? 16 : 8;
    if (size < header) {
        return false;
    }
    if (version_ == 2) {
        if (get32(data + 8) != 0xfeedface) {
            return false;
        }
        muxRx_ = get16(data + 14);
    }
    data += header;
    size -= header;
    if (state_ == Version) {
        if (protocol || size != 12 || (get32(data) != 1 && get32(data) != 2)) {
            return false;
        }
        version_ = get32(data);
        if (version_ == 2) {
            const uint8_t setup = 7;
            if (!enqueue(2, &setup, 1)) {
                return false;
            }
        }
        state_ = Connecting;
        if (!tcp(2, NULL, 0)) {
            return false;
        }
        tx_ = 1;
        return true;
    }
    if (protocol == 1) {
        return size && data[0] != 3;
    }
    if (protocol != 6 || size < 20) {
        return false;
    }
    const size_t offset = size_t(data[12] >> 4) * 4;
    if (offset < 20 || offset > size) {
        return false;
    }
    if (get16(data) != kPort || get16(data + 2) != source_) {
        return true; // an earlier attempt's segment
    }
    const uint8_t flags = data[13];
    if (state_ == Refused) {
        return true;
    }
    if (state_ == Connecting && (flags & 4)) {
        state_ = Refused; // nothing listens: the phone app is closed or in the background
        return true;
    }
    const uint32_t seq = get32(data + 4), ack = get32(data + 8);
    if ((flags & 5) || !(flags & 16) ||
        uint32_t(ack - acknowledged_) > uint32_t(tx_ - acknowledged_)) {
        return false;
    }
    window_ = uint32_t(get16(data + 14)) << 8;
    acknowledged_ = ack;
    if (state_ == Connecting) {
        if (flags != 18 || ack != 1 || size != offset) {
            return false;
        }
        rx_ = seq + 1;
        state_ = Connected;
        return tcp(16, NULL, 0);
    }
    const size_t payload = size - offset;
    if ((flags & ~uint8_t(24)) || seq != rx_ || payload > kLimit - input_.size()) {
        return false;
    }
    input_.insert(input_.end(), data + offset, data + size);
    rx_ += uint32_t(payload);
    return !payload || tcp(16, NULL, 0);
}
size_t AppleMux::writable() const {
    // Segments follow one another without waiting for the phone's acknowledgement, as
    // far as its window allows: the cable loses nothing, so none is ever sent again.
    const uint32_t flying = tx_ - acknowledged_;
    return ready() && output_.empty() && flying < window_
               ? std::min(size_t(window_ - flying), kChunk)
               : 0;
}
bool AppleMux::send(const uint8_t *data, size_t size) {
    if (!size || size > writable() || !tcp(16, data, size)) {
        return false;
    }
    tx_ += uint32_t(size);
    return true;
}
bool AppleMux::connect() {
    if (state_ != Refused) {
        return false;
    }
    source_ = uint16_t(source_ == 65535 ? kSource : source_ + 1);
    tx_ = acknowledged_ = rx_ = window_ = 0;
    input_.clear();
    state_ = Connecting;
    if (!tcp(2, NULL, 0)) {
        return false;
    }
    tx_ = 1;
    return true;
}
bool AppleMux::finish() {
    return ready() && tcp(4, NULL, 0);
}
bool AppleMux::consumed(size_t size) {
    if (!ready() || size > input_.size()) {
        return false;
    }
    const size_t before = (kLimit - input_.size()) >> 8;
    input_.erase(input_.begin(), input_.begin() + static_cast<ptrdiff_t>(size));
    return before || tcp(16, NULL, 0);
}
} // namespace usb
} // namespace nbt
