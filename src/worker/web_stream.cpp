// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/web.hpp"
#include <fcntl.h>
#include <stdio.h>
#include <utility>
namespace nbt {
namespace worker {
bool WebServer::acceptStream(core::UniqueFd fd, const char *target, uint64_t now) {
    if (!fd.valid() || fd.get() >= FD_SETSIZE || !target ||
        fcntl(fd.get(), F_SETFD, FD_CLOEXEC) < 0 || fcntl(fd.get(), F_SETFL, O_NONBLOCK) < 0) {
        return false;
    }
    for (unsigned i = 0; i < kWebClients; ++i) {
        if (!clients_[i].valid()) {
            snprintf(targets_[i], sizeof(targets_[i]), "%s", target);
            via_[i] = 0;
            clients_[i].acceptClient(std::move(fd), now);
            return true;
        }
    }
    return false;
}
} // namespace worker
} // namespace nbt
