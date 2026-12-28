// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/bytes.hpp"
#include "nbt/kombi/pip.hpp"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>

namespace nbt {
namespace kombi {
namespace {
constexpr unsigned headerSize = 16;
constexpr uint16_t guidanceService = 0xb006, displayService = 0xb009;

bool wait(int fd, short events, uint64_t deadline) {
    pollfd slot = {fd, events, 0};
    for (;;) {
        const uint64_t now = timeMs();
        if (!now || now >= deadline || deadline - now > 2000) {
            return false;
        }
        int n = poll(&slot, 1, int(deadline - now));
        if (n >= 0 || errno != EINTR) {
            return n == 1 && slot.revents == events;
        }
    }
}

bool local(core::UniqueFd &fd, int type, const char *source) {
    sockaddr_in a = {};
    a.sin_family = AF_INET;
#ifdef __QNX__
    a.sin_len = sizeof(a);
#endif
    if (!source || inet_pton(AF_INET, source, &a.sin_addr) != 1 || !a.sin_addr.s_addr) {
        return false;
    }
    fd.reset(socket(AF_INET, type, 0));
    return fd.valid() && !fcntl(fd.get(), F_SETFD, FD_CLOEXEC) &&
           !fcntl(fd.get(), F_SETFL, O_NONBLOCK) &&
           !bind(fd.get(), reinterpret_cast<sockaddr *>(&a), sizeof(a));
}
bool peer(core::UniqueFd &fd, const Endpoints &ep, uint16_t port, int type, uint64_t end) {
    sockaddr_in a = {};
    a.sin_family = AF_INET;
#ifdef __QNX__
    a.sin_len = sizeof(a);
#endif
    a.sin_port = htons(port);
    if (!ep.receiver || !port || inet_pton(AF_INET, ep.receiver, &a.sin_addr) != 1 ||
        !local(fd, type, ep.source)) {
        return false;
    }
    int error = 0;
    socklen_t size = sizeof(error);
    if (connect(fd.get(), reinterpret_cast<sockaddr *>(&a), sizeof(a)) &&
        (errno != EINPROGRESS || !wait(fd.get(), POLLOUT, end) ||
         getsockopt(fd.get(), SOL_SOCKET, SO_ERROR, &error, &size) || error)) {
        return false;
    }
    const int enabled = 1;
    return type == SOCK_DGRAM ||
           !setsockopt(fd.get(), IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled));
}

bool exchange(int fd, short mode, uint8_t *p, size_t count, uint64_t end) {
    while (count) {
        if (!wait(fd, mode, end)) {
            return false;
        }
        ssize_t n = mode == POLLIN ? recv(fd, p, count, 0) : send(fd, p, count, MSG_NOSIGNAL);
        if (n < 0 && (errno == EAGAIN || errno == EINTR || errno == EWOULDBLOCK)) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        count -= size_t(n);
        p += n;
    }
    return true;
}

void envelope(uint8_t *out, uint16_t service, uint16_t command, unsigned payload, uint16_t client,
              uint16_t session, uint8_t type) {
    put16(out, service);
    put16(out + 2, command);
    put32(out + 4, payload + 8);
    put16(out + 8, client);
    put16(out + 10, session);
    put16(out + 12, 0x0101);
    out[14] = type;
    out[15] = 0;
}

// A server cookie is an idle heartbeat. Consume only whole messages, within
// the same deadline. A cookie never satisfies a pending request.
bool receive(int fd, Packet &p, uint64_t end, bool idle = false) {
    for (unsigned attempt = 0; attempt < 5; ++attempt) {
        if (!exchange(fd, POLLIN, p.data, headerSize, end)) {
            return false;
        }
        const uint32_t length = get32(p.data + 4);
        if (length == 8 && get32(p.data) == 0xffff8000) {
            if (idle) {
                p.size = 0;
                return true;
            }
            continue;
        }
        if (length < 8 || length > sizeof(p.data) - 8) {
            return false;
        }
        p.size = length + 8;
        return exchange(fd, POLLIN, p.data + headerSize, length - 8, end);
    }
    return false;
}
} // namespace

bool Packet::valid() const {
    return size >= headerSize && size <= sizeof(data) && get16(data + 12) == 0x0101 &&
           get32(data + 4) == size - 8;
}
uint8_t Packet::sink() const {
    if (!valid() || size != headerSize + 13 || get16(data) != displayService ||
        get16(data + 2) != 0x8001 || data[14] != 2 || data[15]) {
        return 0;
    }
    // Scale is informational. Match the destination and both dimensions.
    for (uint8_t id = NBT_HUD_277_160; id <= NBT_HUD_460_237; ++id) {
        unsigned w, h;
        if (dimensions(id, w, h) && w == get16(data + 24) && h == get16(data + 26) &&
            data[28] == (id != NBT_HUD_277_160)) {
            return id;
        }
    }
    return 0;
}
bool Network::hasSource() const {
    core::UniqueFd probe;
    return local(probe, SOCK_DGRAM, ep_.source);
}

bool Network::subscribe(bool enable) {
    sockaddr_in source = {};
    socklen_t length = sizeof(source);
    if (getsockname(sink_.get(), reinterpret_cast<sockaddr *>(&source), &length) ||
        !source.sin_port || !source.sin_addr.s_addr) {
        return false;
    }
    // SOME/IP-SD SubscribeEventgroup. Advertise the actual TCP endpoint.
    uint8_t message[56] = {};
    if (!++discovery_) {
        ++discovery_;
    }
    envelope(message, 0xffff, 0x8100, 40, 0, discovery_, 2);
    message[16] = 0xc0;
    put32(message + 20, 16);
    uint8_t *entry = message + 24;
    entry[0] = 6;
    entry[3] = 0x10;
    put16(entry + 4, displayService);
    put16(entry + 6, 1);
    entry[8] = 1;
    entry[11] = enable ? 30 : 0;
    put16(entry + 14, 1);
    put32(message + 40, 12);
    uint8_t *option = message + 44;
    put16(option, 9);
    option[2] = 4;
    memcpy(option + 4, &source.sin_addr, 4);
    option[9] = IPPROTO_TCP;
    memcpy(option + 10, &source.sin_port, 2);
    if (send(sd_.get(), message, sizeof(message), MSG_NOSIGNAL) != sizeof(message)) {
        return false;
    }
    renewal_ = enable ? timeMs() + 10000 : 0;
    return true;
}
uint8_t Network::attach(uint64_t deadline) {
    if (sink_.valid() || !peer(sink_, ep_, ep_.display, SOCK_STREAM, deadline) ||
        !peer(sd_, ep_, ep_.discovery, SOCK_DGRAM, deadline) || !subscribe(true)) {
        return 0;
    }
    pollfd ready = {sink_.get(), POLLIN, 0};
    const uint64_t now = timeMs();
    if (!now || deadline <= now ||
        (deadline - now > 200 && !poll(&ready, 1, 160) && !subscribe(true))) {
        return 0;
    }
    Packet p;
    return receive(sink_.get(), p, deadline) ? p.sink() : 0;
}
bool Network::acknowledge(uint8_t target, uint64_t deadline) {
    uint8_t msg[18] = {};
    envelope(msg, displayService, 1, 2, 1, 0, 1);
    msg[16] = target != NBT_HUD_277_160;
    return exchange(sink_.get(), POLLOUT, msg, sizeof(msg), deadline);
}
bool Network::connectGuide(uint64_t end) {
    return peer(guide_, ep_, ep_.guidance, SOCK_STREAM, end);
}
Response Packet::response(uint16_t method, uint32_t request) const {
    if (!valid() || get16(data) != guidanceService || get16(data + 2) != method ||
        get32(data + 8) != request) {
        return Response::Failed;
    }
    if (method == 2 && size == headerSize && data[14] == 0x81 && data[15] == 0x21) {
        return Response::InvalidHandle;
    }
    return data[14] == 0x80 && !data[15] ? Response::Accepted : Response::Failed;
}
Response Network::call(const Command &cmd, Packet &reply, uint64_t end) {
    if (!guide_.valid() || !cmd.size || cmd.size > sizeof(cmd.bytes)) {
        return Response::Failed;
    }
    uint8_t wire[headerSize + sizeof(cmd.bytes)];
    if (!++sequence_) {
        ++sequence_;
    }
    envelope(wire, guidanceService, cmd.method, unsigned(cmd.size), 0x434e, sequence_, 0);
    memcpy(wire + headerSize, cmd.bytes, cmd.size);
    if (!exchange(guide_.get(), POLLOUT, wire, cmd.size + headerSize, end) ||
        !receive(guide_.get(), reply, end)) {
        return Response::Failed;
    }
    return reply.response(cmd.method, get32(wire + 8));
}

bool Network::monitor(uint8_t target) {
    const uint64_t now = timeMs();
    if (!now || !target || !sink_.valid() || (now >= renewal_ && !subscribe(true))) {
        return false;
    }
    pollfd sockets[] = {{sink_.get(), POLLIN, 0}, {guide_.get(), POLLIN, 0}};
    if (poll(sockets, 2, 0) < 0) {
        return false;
    }
    for (const auto &socket : sockets) {
        if (socket.revents) {
            Packet p;
            if (socket.revents != POLLIN || !receive(socket.fd, p, now + 60, true) ||
                (p.size && (socket.fd != sink_.get() || p.sink() != target ||
                            !acknowledge(target, now + 90)))) {
                return false;
            }
        }
    }
    return true;
}
bool Network::detach() {
    const bool ok = !renewal_ || subscribe(false);
    renewal_ = 0;
    guide_.reset();
    sd_.reset();
    sink_.reset();
    return ok;
}
} // namespace kombi
} // namespace nbt
