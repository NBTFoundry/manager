// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/phone_wire.hpp"
#include <string.h>
#include <sys/socket.h>
namespace nbt {
namespace worker {
namespace phonewire {
int decode(const uint8_t *p, size_t n, Frame &f) {
    if (n < kHeader) {
        return 0;
    }
    const size_t size = (static_cast<size_t>(p[6]) << 8) | p[7];
    if (memcmp(p, "NBU1", 4) || p[4] < Hello || p[4] > Heartbeat || p[5] || size > kPayload ||
        (p[4] != Data && p[4] != Hello && size)) {
        return -1;
    }
    const uint32_t id = (static_cast<uint32_t>(p[8]) << 24) | (static_cast<uint32_t>(p[9]) << 16) |
                        (static_cast<uint32_t>(p[10]) << 8) | p[11];
    if ((p[4] == Hello || p[4] == Heartbeat) != (id == 0)) {
        return -1;
    }
    if (n < kHeader + size) {
        return 0;
    }
    f.kind = p[4];
    f.id = id;
    f.data = p + kHeader;
    f.size = size;
    return static_cast<int>(kHeader + size);
}
void roomy(int fd) {
    const int room = 65536;
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &room, sizeof(room));
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &room, sizeof(room));
}
size_t encode(uint8_t *out, uint8_t kind, uint32_t id, const uint8_t *data, size_t size) {
    if (!out || size > kPayload || (size && !data)) {
        return 0;
    }
    memcpy(out, "NBU1", 4);
    out[4] = kind;
    out[5] = 0;
    out[6] = static_cast<uint8_t>(size >> 8);
    out[7] = static_cast<uint8_t>(size);
    for (unsigned i = 0; i < 4; ++i) {
        out[8 + i] = static_cast<uint8_t>(id >> (24 - 8 * i));
    }
    if (size) {
        memcpy(out + kHeader, data, size);
    }
    return kHeader + size;
}
} // namespace phonewire
} // namespace worker
} // namespace nbt
