// SPDX-License-Identifier: MPL-2.0
// Capability `spp` (bridge 1.21, docs/spp-bridge.md).
#include "nbt/log.h"
#include "nbt/process/car_link_services.hpp"
#include "nbt/process/wireless_log.hpp"
#include "nbt/spp_wire.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

namespace nbt {
namespace process {

bool sppNodePath(unsigned node, char *out, size_t size) {
    const char *dir = "/dev";
#ifdef NBT_TESTING
    if (getenv("NBT_TEST_SPP_DIR")) {
        dir = getenv("NBT_TEST_SPP_DIR");
    }
#endif
    const int n = snprintf(out, size, "%s/btspp%u", dir, node);
    return node < NBT_SPP_NODES && n > 0 && static_cast<size_t>(n) < size;
}

SppService::~SppService() {
    stopThread();
}

bool SppService::start(const char *app, int fd) {
    return startThread(app, fd);
}

void SppService::stop() {
    stopThread();
}

void SppService::answer(uint8_t kind, uint8_t node, uint8_t argument, int descriptor) {
    uint8_t data[NBT_SPP_WIRE_SIZE];
    if (nbt_spp_wire_encode(kind, node, argument, data, sizeof(data)) < 0) {
        return;
    }
    if (descriptor < 0) {
        (void)tell(data, sizeof(data));
        return;
    }
    // The open link goes with the answer; the host keeps no copy.
    if (!hand(data, sizeof(data), descriptor)) {
        nbt_logf("host %s: SPP link %u not handed over (errno %d)", app_,
                 static_cast<unsigned>(node), errno);
    }
}

void SppService::datagram(const uint8_t *data, size_t size) {
    nbt_spp_datagram d;
    if (nbt_spp_wire_decode(data, size, &d)) {
        answer(NBT_SPP_OPENED, 0, NBT_SPP_MALFORMED, -1);
        return;
    }
    char path[200];
    struct stat st;
    if (d.kind == NBT_SPP_LIST) {
        uint8_t present = 0;
        for (unsigned i = 0; i < NBT_SPP_NODES; ++i) {
            if (sppNodePath(i, path, sizeof(path)) && !stat(path, &st)) {
                present = static_cast<uint8_t>(present | (1u << i));
            }
        }
        static int logged = -1; // the links last logged: on a change only
        if (present != logged) {
            logged = present;
            wirelessLog("spp nodes=0x%02x", static_cast<unsigned>(present));
        }
        answer(NBT_SPP_NODES_KIND, 0, present, -1);
        return;
    }
    if (d.kind != NBT_SPP_OPEN) {
        answer(NBT_SPP_OPENED, 0, NBT_SPP_MALFORMED, -1);
        return;
    }
    if (!sppNodePath(d.node, path, sizeof(path)) || stat(path, &st)) {
        answer(NBT_SPP_OPENED, d.node, NBT_SPP_ABSENT, -1);
        return;
    }
    // A device node only: never a file someone left at that path.
    const int link = S_ISCHR(st.st_mode)
#ifdef NBT_TESTING
                             || (getenv("NBT_TEST_SPP_DIR") && !S_ISDIR(st.st_mode))
#endif
                         ? open(path, O_RDWR | O_NOCTTY)
                         : -1;
    if (link < 0) {
        nbt_logf("host %s: SPP link %u did not open (errno %d)", app_,
                 static_cast<unsigned>(d.node), errno);
        wirelessLog("spp open btspp%u failed errno=%d", static_cast<unsigned>(d.node), errno);
        answer(NBT_SPP_OPENED, d.node, NBT_SPP_FAILED, -1);
        return;
    }
    nbt_logf("host %s: SPP link %u opened for the application", app_,
             static_cast<unsigned>(d.node));
    if (wirelessLogOn()) { // its readiness, nothing read or written: the data is the app's
        struct pollfd ready = {link, POLLIN | POLLOUT, 0};
        char state[16] = "none";
        if (poll(&ready, 1, 0) > 0) {
            snprintf(state, sizeof(state), "%s%s%s%s", ready.revents & POLLIN ? "in" : "",
                     ready.revents & POLLOUT ? "out" : "", ready.revents & POLLERR ? "err" : "",
                     ready.revents & POLLHUP ? "hup" : "");
        }
        wirelessLog("spp open btspp%u ok %s ready=%s", static_cast<unsigned>(d.node),
                    S_ISCHR(st.st_mode) ? "chr" : "file", state);
    }
    answer(NBT_SPP_OPENED, d.node, NBT_SPP_OK, link);
    close(link);
}

} // namespace process
} // namespace nbt
