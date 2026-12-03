// SPDX-License-Identifier: MPL-2.0
// AccessoryService's pump: what USB did (devices plugged and unplugged, reads,
// finished writes, ended links), passed on to the application.
#include "nbt/process/accessory_service.hpp"

#include "nbt/log.h"

#include <poll.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace nbt {
namespace process {

namespace {

const unsigned kReadsPerRound = 64; // per link, then the others get their turn
const int kTickMs = 1000;

uint64_t monotonicMs() {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<uint64_t>(now.tv_sec) * 1000u +
           static_cast<uint64_t>(now.tv_nsec) / 1000000u;
}

} // namespace

void AccessoryService::devices() {
    usb::AccessoryInfo now[8];
    const size_t count = port_.accessories(now, 8);
    for (size_t i = 0; i < toldCount_; ++i) {
        bool still = false;
        for (size_t j = 0; j < count && !still; ++j) {
            still = !strcmp(now[j].key, told_[i].key);
        }
        if (!still) {
            tell(NBT_ACCESSORY_UNPLUGGED, NBT_ACCESSORY_NO_LINK, 0, 0,
                 reinterpret_cast<const uint8_t *>(told_[i].key), strlen(told_[i].key));
        }
    }
    for (size_t j = 0; j < count; ++j) {
        bool known = false;
        for (size_t i = 0; i < toldCount_ && !known; ++i) {
            known = !strcmp(now[j].key, told_[i].key);
        }
        if (!known) {
            tell(NBT_ACCESSORY_PLUGGED, NBT_ACCESSORY_NO_LINK, now[j].presentAtStart ? 1u : 0u,
                 static_cast<uint32_t>(now[j].vendor) << 16 | now[j].product,
                 reinterpret_cast<const uint8_t *>(now[j].key), strlen(now[j].key));
        }
    }
    memcpy(told_, now, sizeof(now[0]) * count);
    toldCount_ = count;
}

void AccessoryService::links() {
    pthread_mutex_lock(&links_);
    for (unsigned link = 0; link < NBT_ACCESSORY_LINKS && !stopping_; ++link) {
        const uint8_t *data;
        size_t size;
        uint32_t sequence;
        for (unsigned n = 0; n < kReadsPerRound && port_.received(link, data, size, sequence);
             ++n) {
            if (size &&
                !tell(NBT_ACCESSORY_DATA, static_cast<uint8_t>(link), 0, sequence, data, size)) {
                break; // the application is gone
            }
            port_.release(link);
        }
        const int written = port_.written(link);
        if (written >= 0) {
            tell(NBT_ACCESSORY_WRITTEN, static_cast<uint8_t>(link), static_cast<uint8_t>(written));
        }
        uint8_t reason;
        char why[96];
        if (port_.ended(link, reason, why, sizeof(why))) {
            tell(NBT_ACCESSORY_ENDED, static_cast<uint8_t>(link), reason, 0,
                 reinterpret_cast<const uint8_t *>(why), strlen(why));
        }
    }
    pthread_mutex_unlock(&links_);
}

void AccessoryService::pumpLoop() {
    uint64_t nextTick = 0;
    while (!stopping_) {
        struct pollfd ready = {wake_[0], POLLIN, 0};
        if (poll(&ready, 1, kTickMs) > 0) {
            char drain[64];
            while (read(wake_[0], drain, sizeof(drain)) > 0) {
            }
        }
        if (stopping_ || !ready_) {
            continue;
        }
        const uint64_t now = monotonicMs();
        if (now >= nextTick) {
            port_.tick();
            nextTick = now + kTickMs;
        }
        if (toldSession_ != session_) {
            toldSession_ = session_; // a new session: every accessory is told again
            toldCount_ = 0;
        }
        devices();
        links();
    }
}
} // namespace process
} // namespace nbt
