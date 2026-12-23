// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/bytes.hpp"
#include "nbt/kombi/pip.hpp"

namespace nbt {
namespace kombi {
bool Pip::ready() {
    const uint64_t now = timeMs();
    if (fault_ || !now) {
        return false;
    }
    if (!target_ && (!checked_ || now - checked_ >= 2000)) {
        checked_ = now;
        available_ = net_.hasSource();
    }
    return target_ || available_;
}

uint8_t Pip::discover() {
    if (target_ || !ready() || !state_.permits(false)) {
        return 0;
    }
    const uint8_t offered = net_.attach(timeMs() + 400);
    fault_ = !net_.detach();
    return !fault_ && pipTarget(j29_, offered) ? offered : 0;
}

bool Pip::service() {
    return target_ && !fault_ && state_.permits(false) && net_.monitor(target_);
}

bool Pip::write(const uint8_t *pixels, size_t size) {
    if (!pixels || !service() ||
        (size != nbt_hud_video_bytes(target_) && size != NBT_HUD_CANVAS_BYTES)) {
        return false;
    }
    shown_ = true;
    return surface_.show(target_, pixels, size);
}

bool Pip::start(uint8_t target) {
    if (target_ || fault_ || !pipTarget(j29_, target) || !state_.permits(false)) {
        return false;
    }
    const uint64_t end = timeMs() + 650;
    // Discovery is advisory. Confirm the sink again before modifying any state.
    if (net_.attach(end) != target || !state_.permits(false) || !surface_.create()) {
        fault_ = !net_.detach();
        return false;
    }
    target_ = target;
    if (service() && net_.acknowledge(target, end) && net_.connectGuide(end) && check(end) &&
        change(false, end)) {
        return true;
    }
    close(Finish::ClearOwnFrame);
    return false;
}

bool Pip::check(uint64_t end) {
    // All recorded factory requests use handle 200. Creating an already
    // active controller resets its graph, so try the read-only check first.
    handle_ = 200;
    Packet reply;
    Command cmd;
    if (!service() || !guidance(cmd, handle_, false, 0)) {
        return false;
    }
    Response status = net_.call(cmd, reply, end);
    if (!j29_ && status == Response::InvalidHandle) {
        // Cold G30 only. Never infer inactivity from a timeout, a missing
        // picture resource (availability zero) or a malformed response.
        if (!service() || !guidance(cmd, 0, false, 0) ||
            net_.call(cmd, reply, end) != Response::Accepted || reply.size < 20) {
            return false;
        }
        handle_ = get32(reply.data + 16);
        if (!handle_ || !service() || !guidance(cmd, handle_, false, 0)) {
            return false;
        }
        status = net_.call(cmd, reply, end);
    }
    return status == Response::Accepted && reply.size == 17 && reply.data[16] <= 1;
}

bool Pip::change(bool stop, uint64_t end) {
    const unsigned steps = stop ? CancelCount : SetupCount;
    for (unsigned i = stop ? 0u : 1u; i < steps; ++i) {
        Command request;
        Packet response;
        if (!state_.permits(stop) || !net_.monitor(target_) ||
            !guidance(request, handle_, stop, i)) {
            return false;
        }
        // Selection changes in the first control update. A resource
        // check alone never entitles us to cancel another controller.
        if (!stop && request.method == 9) {
            changed_ = true;
        }
        if (net_.call(request, response, end) != Response::Accepted) {
            return false;
        }
    }
    return true;
}

bool Pip::close(Finish reason) {
    bool ok = true;
    if (target_) {
        if (changed_ && reason == Finish::ClearOwnFrame && state_.permits(true) &&
            net_.monitor(target_)) {
            if (shown_ && state_.permits(false)) {
                ok = surface_.show(target_, nullptr, 0);
            }
            ok = change(true, timeMs() + 650) && ok;
        }
        ok = surface_.destroy() && ok;
    }
    target_ = 0;
    handle_ = 0;
    changed_ = shown_ = false;
    ok = net_.detach() && ok;
    if (!ok) {
        fault_ = true;
    }
    return ok;
}
} // namespace kombi
} // namespace nbt
