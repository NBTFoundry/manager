// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/display_pip.hpp"
#include <new>
#include <utility>
namespace nbt {
namespace process {
namespace {
using kombi::Finish;
using kombi::Vehicle;

// Keep the entire 160 x 96 drawing visible, including the corners. The three
// accepted PiP destinations are all wider than this aspect ratio.
void expand(const nbt_hud_packet &packet, uint8_t *out, unsigned w, unsigned h) {
    uint8_t pixels[NBT_HUD_BYTES];
    hudPixels(packet, pixels);
    const unsigned fit = h * NBT_HUD_WIDTH / NBT_HUD_HEIGHT, left = (w - fit) / 2;
    const uint8_t bgra[][4] = {
        {0, 0, 0, 255}, {255, 255, 255, 255}, {255, 238, 0, 255}, {0, 186, 255, 255}};
    for (unsigned y = 0; y < h; ++y) {
        const unsigned row = y * NBT_HUD_HEIGHT / h * NBT_HUD_WIDTH;
        for (unsigned x = 0; x < w; ++x) {
            unsigned index = 0;
            if (x >= left && x - left < fit) {
                unsigned i = row + (x - left) * NBT_HUD_WIDTH / fit;
                index = (pixels[i / 4] >> (6 - 2 * (i % 4))) & 3;
            }
            memcpy(out, bgra[index], 4);
            out += 4;
        }
    }
}

class PipDisplay final : public Display {
public:
    PipDisplay(std::unique_ptr<Display> guidance, kombi::Guard &guard, kombi::Receiver &receiver,
               bool j29)
        : guidance_(std::move(guidance)), guard_(guard), receiver_(receiver), j29_(j29) {
    }
    ~PipDisplay() override {
        close(Finish::Interrupted);
    }
    unsigned capabilities() const override {
        const bool ready = !retry_ && guard_.read() == Vehicle::Parked && receiver_.ready();
        return guidance_->capabilities() |
               (ready ? NBT_HUD_MAP | NBT_HUD_GRAPHICS | NBT_HUD_STREAM : 0u);
    }
    bool settled() const override {
        return !target_ && !receiver_.pending() && guidance_->settled();
    }
    uint8_t target() const override {
        return target_;
    }
    bool tick(const nbt_hud_packet &packet, uint64_t now, const uint8_t *video) override {
        const uint8_t kind = packet.frame.kind;
        if (now >= retry_) {
            retry_ = 0;
        }
        // Never start typed guidance or another picture over an unconfirmed end.
        if (receiver_.pending()) {
            if (kind == NBT_HUD_YIELD) {
                return receiver_.close(Finish::Yield);
            }
            receiver_.recover();
            return true;
        }
        if (kind != NBT_HUD_IMAGE && kind != NBT_HUD_DRAW && kind != NBT_HUD_VIDEO) {
            if (!close(kind == NBT_HUD_YIELD ? Finish::Yield : Finish::ClearOwnFrame)) {
                return false;
            }
            if (receiver_.pending()) {
                return true;
            }
            typed_ = kind != NBT_HUD_CLEAR && kind != NBT_HUD_YIELD;
            return guidance_->tick(packet, now);
        }
        const bool streaming = kind == NBT_HUD_VIDEO;
        const uint8_t format = streaming ? packet.frame.detail : 0;
        if ((streaming && (!video || nbt_hud_number(packet.frame))) ||
            (format && (!kombi::pipTarget(j29_, format) || (target_ && target_ != format))) ||
            retry_ || !nbt_hud_valid(packet.frame, now) || guard_.read() != Vehicle::Parked) {
            return close(Finish::ClearOwnFrame);
        }
        if (!target_) {
            // The text driver may still owe a stop from this process or its predecessor.
            if (typed_ || !guidance_->settled()) {
                nbt_hud_packet clear = {};
                clear.frame = nbt_hud_make(NBT_HUD_CLEAR, now);
                if (!guidance_->tick(clear, now)) {
                    return false;
                }
                typed_ = false;
                if (!guidance_->settled()) {
                    return true;
                }
            }
            if (!open(format)) {
                retry_ = kombi::timeMs() + 2000;
                return true;
            }
        }
        if (!receiver_.service()) {
            retry_ = now + 1000;
            return close(Finish::Yield);
        }
        // The display loop also services ownership and keepalives between updates.
        if (posted_ && (streaming ? nbt_hud_time(packet.frame) == stamp_ : now < next_)) {
            return true;
        }
        if (!streaming) {
            if (!pixels_) {
                pixels_.reset(new (std::nothrow) uint8_t[nbt_hud_video_bytes(target_)]);
            }
            if (!pixels_) {
                return close(Finish::ClearOwnFrame);
            }
            expand(packet, pixels_.get(), w_, h_);
        }
        // Connecting, subscribing and setting up guidance take time. Do not
        // put a drawing on screen after its producer's lease has expired.
        const uint64_t at = kombi::timeMs();
        if (!nbt_hud_valid(packet.frame, at)) {
            return close(Finish::ClearOwnFrame);
        }
        if (!receiver_.write(streaming ? video : pixels_.get(),
                             nbt_hud_video_bytes(streaming ? format : target_))) {
            retry_ = at + 1000;
            return close(Finish::ClearOwnFrame);
        }
        posted_ = true;
        stamp_ = streaming ? nbt_hud_time(packet.frame) : 0;
        next_ = at + (streaming ? 0 : 200);
        return true;
    }

private:
    bool open(uint8_t format) {
        const uint8_t sink = receiver_.discover();
        if (!kombi::pipTarget(j29_, sink) || (format && format != sink) ||
            !kombi::dimensions(sink, w_, h_) || !receiver_.start(sink)) {
            return false;
        }
        target_ = sink;
        return true;
    }
    bool close(Finish reason) {
        if (!target_) {
            return true;
        }
        target_ = 0;
        posted_ = false;
        pixels_.reset();
        return receiver_.close(guard_.permits(true) ? reason : Finish::Yield);
    }

    std::unique_ptr<Display> guidance_;
    kombi::Guard &guard_;
    kombi::Receiver &receiver_;
    const bool j29_;
    std::unique_ptr<uint8_t[]> pixels_;
    unsigned w_ = 0, h_ = 0;
    uint64_t retry_ = 0, next_ = 0, stamp_ = 0;
    uint8_t target_ = 0;
    bool typed_ = false, posted_ = false;
};
} // namespace
std::unique_ptr<Display> pipDisplay(std::unique_ptr<Display> guidance, kombi::Guard &guard,
                                    kombi::Receiver &receiver, bool j29) {
    if (!guidance) {
        return nullptr;
    }
    return std::unique_ptr<Display>(new (std::nothrow)
                                        PipDisplay(std::move(guidance), guard, receiver, j29));
}
} // namespace process
} // namespace nbt
