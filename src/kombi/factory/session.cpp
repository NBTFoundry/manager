// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/bytes.hpp"
#include "nbt/kombi/pip.hpp"

namespace nbt {
namespace kombi {
bool Pip::ready() {
    const uint64_t now = timeMs();
    if (pending() || fault_ || !now) {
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

// A changed B009 offer is consumed only once. An empty socket afterwards
// cannot give this session back the right to post, blank or cancel.
bool Pip::owns(bool cleanup) {
    if (lost_ || !target_ || fault_ || !state_.permits(cleanup) || !net_.monitor(target_) ||
        (end_.target() && !end_.current(!cleanup))) {
        lost_ = true;
        if (end_.target()) {
            end_.forget();
        }
        return false;
    }
    return true;
}

bool Pip::service() {
    return owns(false);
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
    if (target_ || pending() || fault_ || !pipTarget(j29_, target) || !state_.permits(false)) {
        return false;
    }
    const uint64_t end = timeMs() + 650;
    // Discovery is advisory. Confirm the sink again before modifying any state.
    if (net_.attach(end) != target || !state_.permits(false) || !surface_.create()) {
        fault_ = !net_.detach();
        return false;
    }
    target_ = target;
    lost_ = false;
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
        if (!owns(stop) || !guidance(request, handle_, stop, i)) {
            return false;
        }
        // Selection changes in the first control update. A resource
        // check alone never entitles us to cancel another controller.
        if (!stop && !end_.target() && request.method == 9 &&
            (!end_.remember(target_, handle_) || !owns(false))) {
            return false;
        }
        if (net_.call(request, response, end) != Response::Accepted) {
            return false;
        }
    }
    return true;
}

// Recovery uses a new connection. Only check the saved controller, never
// create one, post a blank, or change the destination to get it back.
bool Pip::resume(uint64_t deadline) {
    const uint8_t offered = net_.attach(deadline);
    if (!offered) {
        return false;
    }
    if (offered != target_) {
        lost_ = true;
        return false;
    }
    Command resource;
    Packet reply;
    if (!net_.connectGuide(deadline) || !owns(true) || !guidance(resource, handle_, false, 0)) {
        return false;
    }
    const Response status = net_.call(resource, reply, deadline);
    if (status == Response::InvalidHandle) {
        lost_ = true;
    }
    return status == Response::Accepted && reply.size == 17 && reply.data[16] <= 1 &&
           change(true, deadline);
}

void Pip::recover() {
    if (!pending()) {
        return;
    }
    const Vehicle state = state_.read();
    if (state == Vehicle::FactoryNavigation || state == Vehicle::ParkingView ||
        state == Vehicle::OtherProducer || !end_.current(false)) {
        end_.forget();
        return;
    }
    const uint64_t now = timeMs();
    if (state == Vehicle::Unknown || now < retry_) {
        return;
    }
    target_ = end_.target();
    handle_ = end_.handle();
    lost_ = false;
    if (resume(now + 650) || (lost_ && end_.target())) {
        end_.forget();
    }
    fault_ = !net_.detach();
    target_ = 0;
    handle_ = 0;
    retry_ = timeMs() + 600;
}

bool Pip::close(Finish reason) {
    bool ok = true;
    if (reason == Finish::Yield) {
        end_.forget();
    } else if (target_ && end_.target() && reason == Finish::ClearOwnFrame) {
        if (owns(true)) {
            if (shown_ && state_.permits(false)) {
                ok = surface_.show(target_, nullptr, 0);
            }
            if (change(true, timeMs() + 650)) {
                end_.forget();
            } else {
                retry_ = timeMs() + 600;
            }
        }
    }
    if (target_) {
        ok = surface_.destroy() && ok;
    }
    target_ = 0;
    handle_ = 0;
    shown_ = false;
    ok = net_.detach() && ok;
    if (!ok) {
        fault_ = true;
    }
    return ok;
}
} // namespace kombi
} // namespace nbt
