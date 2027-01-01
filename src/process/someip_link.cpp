// SPDX-License-Identifier: MPL-2.0
#include "someip_link.hpp"

#include "nbt/log.h"
#include "nbt/util.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

namespace nbt {
namespace process {
namespace {

// The Supra's instrument cluster, the KOMBI: its SOME/IP services on the
// head unit's vlan73 (docs/someip-bridge.md).
const uint32_t kKombiIp = 0xA030C760u; // 160.48.199.96
const uint16_t kKombiPort = 30502;

bool parseAddress(const char *text, uint32_t *ip, uint16_t *port) {
    char host[32];
    const char *colon = text ? strrchr(text, ':') : NULL;
    if (!colon || static_cast<size_t>(colon - text) >= sizeof(host)) {
        return false;
    }
    memcpy(host, text, static_cast<size_t>(colon - text));
    host[colon - text] = 0;
    struct in_addr address;
    char *end = NULL;
    const long value = strtol(colon + 1, &end, 10);
    if (!inet_aton(host, &address) || !end || *end || value <= 0 || value > 65535) {
        return false;
    }
    *ip = ntohl(address.s_addr);
    *port = static_cast<uint16_t>(value);
    return true;
}

} // namespace

using namespace someip;

bool SomeipService::may(const uint8_t *data, size_t size, uint64_t now) {
    nbt_someip_datagram d;
    nbt_someip_header h;
    if (!turn_ || nbt_someip_wire_decode(data, size, &d) || d.kind != NBT_SOMEIP_SEND ||
        links_[d.link].fd < 0 || links_[d.link].unit != NBT_SOMEIP_UNIT_KOMBI ||
        nbt_someip_message_parse(d.payload, d.size, &h)) {
        return true;
    }
    return turn_->take(clusterIpWrite(h.service, h.method, d.payload + NBT_SOMEIP_MESSAGE_HEADER,
                                      d.size - NBT_SOMEIP_MESSAGE_HEADER),
                       now);
}

void SomeipService::handle(const uint8_t *data, size_t size, uint64_t now) {
    nbt_someip_datagram d;
    if (nbt_someip_wire_decode(data, size, &d) || d.kind > NBT_SOMEIP_CLOSE) {
        note("host %s: someip: a malformed datagram (%u bytes) ignored", app_,
             static_cast<unsigned>(size));
        return;
    }
    if (d.kind == NBT_SOMEIP_OPEN) {
        open(d.link, d.payload, d.size, now);
    } else if (d.kind == NBT_SOMEIP_SEND) {
        send(d.link, d.payload, d.size);
    } else if (links_[d.link].fd >= 0) {
        end(d.link, 0, NBT_SOMEIP_OK, 0); // CLOSE
    }
}

void SomeipService::open(unsigned link, const uint8_t *name, size_t size, uint64_t now) {
    Link &l = links_[link];
    if (l.fd >= 0) {
        tell(NBT_SOMEIP_OPENED, link, NBT_SOMEIP_BUSY, 0);
        return;
    }
    const int unit = nbt_someip_unit_find(reinterpret_cast<const char *>(name), size);
    uint32_t ip = 0;
    uint16_t port = 0;
    if (unit < 0 || !nbt_someip_policy_has_unit(&policy_, static_cast<unsigned>(unit))) {
        note("host %s: someip link %u: unit %.*s not in its policy", app_, link,
             static_cast<int>(size), reinterpret_cast<const char *>(name));
        tell(NBT_SOMEIP_OPENED, link, NBT_SOMEIP_UNDECLARED, 0);
        return;
    }
    if (!unitAddress(static_cast<unsigned>(unit), &ip, &port)) {
        tell(NBT_SOMEIP_OPENED, link, NBT_SOMEIP_UNREACHABLE, EINVAL);
        return;
    }
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        tell(NBT_SOMEIP_OPENED, link, NBT_SOMEIP_UNREACHABLE, errno);
        return;
    }
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    (void)fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    struct sockaddr_in to;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr.s_addr = htonl(ip);
    l.fd = fd;
    l.unit = static_cast<uint8_t>(unit);
    l.connected = false;
    l.deadlineMs = now + kConnectMs;
    l.outSize = l.inSize = l.inWant = 0;
    if (connect(fd, reinterpret_cast<struct sockaddr *>(&to), sizeof(to)) == 0) {
        connected(link);
    } else if (errno != EINPROGRESS) {
        const int error = errno;
        note("host %s: someip link %u to %s: no connection (errno %d)", app_, link,
             nbt_someip_unit_name(l.unit), error);
        end(link, NBT_SOMEIP_OPENED, NBT_SOMEIP_UNREACHABLE, error);
    }
}

void SomeipService::connected(unsigned link) {
    Link &l = links_[link];
    int error = 0;
    socklen_t size = sizeof(error);
    if (getsockopt(l.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0) {
        error = errno;
    }
    if (error) {
        note("host %s: someip link %u to %s: no connection (errno %d)", app_, link,
             nbt_someip_unit_name(l.unit), error);
        end(link, NBT_SOMEIP_OPENED, NBT_SOMEIP_UNREACHABLE, error);
        return;
    }
    l.connected = true;
    note("host %s: someip link %u to %s open", app_, link, nbt_someip_unit_name(l.unit));
    tell(NBT_SOMEIP_OPENED, link, NBT_SOMEIP_OK, 0);
    (void)flush(link);
}

void SomeipService::send(unsigned link, const uint8_t *message, size_t size) {
    Link &l = links_[link];
    nbt_someip_header h;
    if (l.fd < 0) {
        tell(NBT_SOMEIP_CLOSED, link, NBT_SOMEIP_ENDED, 0); // closed already, or never opened
        return;
    }
    if (nbt_someip_message_parse(message, size, &h)) {
        end(link, NBT_SOMEIP_CLOSED, NBT_SOMEIP_MALFORMED, 0);
        return;
    }
    if (h.protocol != 1 || h.code ||
        (h.type != NBT_SOMEIP_TYPE_REQUEST && h.type != NBT_SOMEIP_TYPE_REQUEST_NO_RETURN) ||
        h.method > 0x7FFF || !nbt_someip_policy_allows(&policy_, l.unit, h.service, h.method)) {
        note("host %s: someip link %u: %s %04x.%04x type %02x refused (not in its policy)", app_,
             link, nbt_someip_unit_name(l.unit), h.service, h.method, h.type);
        end(link, NBT_SOMEIP_CLOSED, NBT_SOMEIP_REFUSED, 0);
        return;
    }
    if (size > kOutMax - l.outSize) {
        note("host %s: someip link %u: more than %u bytes waiting for %s", app_, link,
             static_cast<unsigned>(kOutMax), nbt_someip_unit_name(l.unit));
        end(link, NBT_SOMEIP_CLOSED, NBT_SOMEIP_FULL, 0);
        return;
    }
    memcpy(l.out + l.outSize, message, size);
    l.outSize += size;
    if (l.connected) {
        (void)flush(link);
    }
}

bool SomeipService::flush(unsigned link) {
    Link &l = links_[link];
    while (l.outSize) {
        const ssize_t n = ::send(l.fd, l.out, l.outSize, 0);
        if (n > 0) {
            memmove(l.out, l.out + n, l.outSize - static_cast<size_t>(n));
            l.outSize -= static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            return true;
        }
        const int error = n < 0 ? errno : EPIPE;
        note("host %s: someip link %u to %s ended (errno %d)", app_, link,
             nbt_someip_unit_name(l.unit), error);
        end(link, NBT_SOMEIP_CLOSED, NBT_SOMEIP_ENDED, error);
        return false;
    }
    return true;
}

void SomeipService::receive(unsigned link) {
    Link &l = links_[link];
    while (!l.inWant || l.inSize < l.inWant) {
        const size_t want = l.inWant ? l.inWant : 8;
        const ssize_t n = recv(l.fd, l.in + l.inSize, want - l.inSize, 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            return;
        }
        if (n <= 0) {
            const int error = n < 0 ? errno : 0;
            note("host %s: someip link %u to %s ended by the unit (errno %d)", app_, link,
                 nbt_someip_unit_name(l.unit), error);
            end(link, NBT_SOMEIP_CLOSED, NBT_SOMEIP_ENDED, error);
            return;
        }
        l.inSize += static_cast<size_t>(n);
        if (!l.inWant && l.inSize == 8) {
            l.inWant = nbt_someip_message_size(l.in, 8);
            if (l.inWant < NBT_SOMEIP_MESSAGE_HEADER) {
                note("host %s: someip link %u: %s sent a message the bridge cannot carry", app_,
                     link, nbt_someip_unit_name(l.unit));
                end(link, NBT_SOMEIP_CLOSED, NBT_SOMEIP_MALFORMED, 0);
                return;
            }
        }
    }
}

bool SomeipService::deliver(unsigned link) {
    Link &l = links_[link];
    uint8_t header[NBT_SOMEIP_WIRE_HEADER] = {NBT_SOMEIP_WIRE_VERSION, NBT_SOMEIP_RECV,
                                              static_cast<uint8_t>(link), 0};
    struct iovec parts[2] = {{header, sizeof(header)}, {l.in, l.inSize}};
    struct msghdr message;
    memset(&message, 0, sizeof(message));
    message.msg_iov = parts;
    message.msg_iovlen = 2;
    const ssize_t n = sendmsg(fd_, &message, 0);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS || errno == EINTR)) {
        return false;
    }
    if (n < 0) {
        appGone_ = true;
        return false;
    }
    l.inSize = l.inWant = 0;
    return true;
}

void SomeipService::end(unsigned link, uint8_t kind, uint8_t reason, int error) {
    Link &l = links_[link];
    if (l.fd >= 0) {
        close(l.fd);
    }
    l.fd = -1;
    l.connected = false;
    l.outSize = l.inSize = l.inWant = 0;
    if (kind) {
        tell(kind, link, reason, error);
    }
}

void SomeipService::tell(uint8_t kind, unsigned link, uint8_t reason, int error) {
    uint8_t payload[4], datagram[NBT_SOMEIP_WIRE_HEADER + 4];
    const size_t size = reason != NBT_SOMEIP_OK && error > 0 ? 4 : 0;
    payload[0] = static_cast<uint8_t>(static_cast<uint32_t>(error) >> 24);
    payload[1] = static_cast<uint8_t>(static_cast<uint32_t>(error) >> 16);
    payload[2] = static_cast<uint8_t>(static_cast<uint32_t>(error) >> 8);
    payload[3] = static_cast<uint8_t>(error);
    const int n = nbt_someip_wire_encode(kind, static_cast<uint8_t>(link), reason,
                                         size ? payload : NULL, size, datagram, sizeof(datagram));
    // Answers are small and rare; one the application's full queue drops is
    // the application's loss (it reads its socket).
    if (!appGone_ && n > 0 && ::send(fd_, datagram, static_cast<size_t>(n), 0) < 0 &&
        errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS) {
        appGone_ = true;
    }
}

bool SomeipService::unitAddress(unsigned unit, uint32_t *ip, uint16_t *port) const {
    if (unit != NBT_SOMEIP_UNIT_KOMBI) {
        return false;
    }
#ifdef NBT_TESTING
    const char *test = getenv("NBT_SOMEIP_KOMBI");
    if (test && *test) {
        return parseAddress(test, ip, port);
    }
#else
    (void)parseAddress;
#endif
    *ip = kKombiIp;
    *port = kKombiPort;
    return true;
}

} // namespace process
} // namespace nbt
