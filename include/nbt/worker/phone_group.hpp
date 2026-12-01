// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_GROUP_HPP
#define NBT_WORKER_PHONE_GROUP_HPP

#include "nbt/worker/wifi_direct_job.hpp"

#include <stdint.h>

namespace nbt {
namespace worker {

/* Phones reach the car on the Wi-Fi Direct group, and phone-started
 * applications need it at any time. Without Miracast coded it is off until
 * asked for: the door (from boot) and the worker (at its start) bring it up,
 * and the manager never switches it off. Pairing is quicker with it up. */
class PhoneGroup {
public:
    explicit PhoneGroup(WifiDirectJob &job) : job_(job), tryMs_(0), tries_(0), up_(false) {
    }
    /* Every loop: when `mayStart`, brings the group up on `iface` at once
     * (three tries, 30 s apart). A group already on (Miracast coded) is only
     * read; one Connectivity is still starting is switched on as it would be. */
    void poll(uint64_t nowMs, const char *iface, bool mayStart);
    /* Up (or already up): nothing more to do. */
    bool up() const {
        return up_;
    }
    /* Not up after its three tries. */
    bool gaveUp() const {
        return !up_ && tries_ >= 3 && !job_.running();
    }

private:
    WifiDirectJob &job_;
    uint64_t tryMs_;
    unsigned tries_;
    bool up_;
};

} // namespace worker
} // namespace nbt

#endif
