// SPDX-License-Identifier: MPL-2.0
// Capability `spp` (bridge 1.21, docs/spp-bridge.md).
#include "nbt/log.h"
#include "nbt/process/car_link_services.hpp"
#include "nbt/spp_wire.h"

#include <errno.h>
#include <fcntl.h>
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
    struct iovec part = {data, sizeof(data)};
    // QNX computes CMSG_SPACE at run time (__cmsg_alignbytes()): a fixed room, its use checked.
    union {
        struct cmsghdr header;
        char room[64];
    } control;
    memset(&control, 0, sizeof(control));
    const size_t space = CMSG_SPACE(sizeof(int));
    if (space > sizeof(control.room)) {
        nbt_logf("host %s: SPP link %u not handed over (control %u bytes)", app_,
                 static_cast<unsigned>(node), static_cast<unsigned>(space));
        return;
    }
    struct msghdr message;
    memset(&message, 0, sizeof(message));
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    message.msg_control = control.room;
    message.msg_controllen = space;
    struct cmsghdr *c = CMSG_FIRSTHDR(&message);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &descriptor, sizeof(int));
    ssize_t sent;
    do {
        sent = sendmsg(fd_, &message, 0);
    } while (sent < 0 && errno == EINTR);
    if (sent != static_cast<ssize_t>(sizeof(data))) {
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
        answer(NBT_SPP_OPENED, d.node, NBT_SPP_FAILED, -1);
        return;
    }
    nbt_logf("host %s: SPP link %u opened for the application", app_,
             static_cast<unsigned>(d.node));
    answer(NBT_SPP_OPENED, d.node, NBT_SPP_OK, link);
    close(link);
}

} // namespace process
} // namespace nbt
