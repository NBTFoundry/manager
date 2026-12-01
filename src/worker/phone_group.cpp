// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/phone_group.hpp"

#include "nbt/log.h"

#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace worker {

void PhoneGroup::poll(uint64_t nowMs, const char *iface, bool mayStart) {
    bool ok = false;
    if (job_.finishBackground(&ok)) {
        up_ = ok;
        nbt_logf("Wi-Fi Direct: group for phones %s", ok ? "up" : "not up");
    }
#ifdef NBT_TESTING
    iface = getenv("NBT_TEST_WFD_KEEP_IFACE"); // only the tests that ask for it
    if (!iface || !iface[0] || !strcmp(iface, "off")) {
        return;
    }
#endif
    if (up_ || !mayStart || tries_ >= 3 || nowMs < tryMs_ || job_.running() || job_.enabledByUs() ||
        !job_.required(iface)) {
        return;
    }
    if (job_.startBackground(iface, nowMs)) {
        ++tries_;
        tryMs_ = nowMs + 30000;
        nbt_logf("Wi-Fi Direct: bringing the group up for phones");
    }
}

} // namespace worker
} // namespace nbt
