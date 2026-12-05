// SPDX-License-Identifier: MPL-2.0
// Capability `tap` (bridge 1.21, docs/tap-bridge.md): a receive-only BPF
// descriptor per rule, its kernel filter (tap_filter.cpp) passing only that
// rule's UDP datagrams or TCP segments; nothing is ever sent on the car's
// network.
#include "nbt/log.h"
#include "nbt/process/car_link_services.hpp"
#include "nbt/tap_wire.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __QNX__
#include <net/bpf.h>
#include <net/if.h>
#endif

namespace nbt {
namespace process {

namespace {

bool testUdp() {
#ifdef NBT_TESTING
    const char *e = getenv("NBT_TEST_TAP_UDP");
    return e && e[0] == '1';
#else
    return false;
#endif
}

} // namespace

TapService::TapService() : policy_(), buffer_(NULL), bufferSize_(0), dropped_(0), tooLarge_(0) {
    for (unsigned i = 0; i < NBT_TAP_POLICY_RULES; ++i) {
        capture_[i] = -1;
        udp_[i] = false;
    }
}

TapService::~TapService() {
    stop();
}

bool TapService::openRule(unsigned rule) {
    const nbt_tap_rule &r = policy_.rules[rule];
    if (testUdp()) {
        // Host tests: the datagrams sent to 127.0.0.1:<port> stand in for the
        // interface's.
        const int s = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in at;
        memset(&at, 0, sizeof(at));
        at.sin_family = AF_INET;
        at.sin_port = htons(r.port);
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (s < 0 || bind(s, reinterpret_cast<struct sockaddr *>(&at), sizeof(at))) {
            if (s >= 0) {
                close(s);
            }
            return false;
        }
        capture_[rule] = s;
        udp_[rule] = true;
        return true;
    }
#ifdef __QNX__
    int fd = open("/dev/bpf", O_RDONLY);
    for (int i = 0; fd < 0 && i < 16; ++i) {
        char path[24];
        snprintf(path, sizeof(path), "/dev/bpf%d", i);
        fd = open(path, O_RDONLY);
    }
    if (fd < 0) {
        return false;
    }
    u_int length = 32768;
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    memcpy(ifr.ifr_name, r.ifname, strlen(r.ifname) + 1);
    TapInsn filter[kTapFilterLength];
    tapFilter(r.protocol, r.port, filter);
    struct bpf_insn insns[kTapFilterLength];
    for (unsigned i = 0; i < kTapFilterLength; ++i) {
        insns[i].code = filter[i].code;
        insns[i].jt = filter[i].jt;
        insns[i].jf = filter[i].jf;
        insns[i].k = filter[i].k;
    }
    struct bpf_program program;
    program.bf_len = kTapFilterLength;
    program.bf_insns = insns;
    u_int on = 1;
#ifdef BIOCSSEESENT
    (void)ioctl(fd, BIOCSSEESENT, &on); // the head unit's own packets too (the default)
#endif
    if (ioctl(fd, BIOCSBLEN, &length) < 0 || ioctl(fd, BIOCSETIF, &ifr) < 0 ||
        ioctl(fd, BIOCIMMEDIATE, &on) < 0 || ioctl(fd, BIOCSETF, &program) < 0 ||
        ioctl(fd, BIOCGBLEN, &length) < 0) {
        close(fd);
        return false;
    }
    if (length > bufferSize_) {
        uint8_t *bigger = static_cast<uint8_t *>(realloc(buffer_, length));
        if (!bigger) {
            close(fd);
            return false;
        }
        buffer_ = bigger;
        bufferSize_ = length;
    }
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    capture_[rule] = fd;
    return true;
#else
    return false;
#endif
}

bool TapService::start(const char *app, const nbt_tap_policy &policy, int fd) {
    stop();
    policy_ = policy;
    dropped_ = tooLarge_ = 0;
    bool on[NBT_TAP_POLICY_RULES] = {false, false, false, false};
    int error[NBT_TAP_POLICY_RULES] = {0, 0, 0, 0};
    // Opened before the thread starts, which then watches them alone.
    for (unsigned i = 0; i < policy_.count; ++i) {
        errno = 0;
        on[i] = openRule(i);
        error[i] = errno;
    }
    if (!startThread(app, fd)) {
        stop();
        return false;
    }
    for (unsigned i = 0; i < policy_.count; ++i) {
        uint8_t out[NBT_TAP_WIRE_HEADER];
        if (!on[i]) {
            nbt_logf("host %s: tap %s:%u@%s off (errno %d)", app_,
                     policy_.rules[i].protocol == NBT_TAP_TCP ? "tcp" : "udp",
                     static_cast<unsigned>(policy_.rules[i].port), policy_.rules[i].ifname,
                     error[i]);
        }
        if (nbt_tap_wire_encode(NBT_TAP_STATE, static_cast<uint8_t>(i),
                                on[i] ? NBT_TAP_ON : NBT_TAP_OFF, NULL, 0, NULL, 0, out,
                                sizeof(out)) > 0) {
            (void)tell(out, sizeof(out));
        }
    }
    return true;
}

void TapService::stop() {
    stopThread();
    for (unsigned i = 0; i < NBT_TAP_POLICY_RULES; ++i) {
        if (capture_[i] >= 0) {
            close(capture_[i]);
            capture_[i] = -1;
        }
        udp_[i] = false;
    }
    free(buffer_);
    buffer_ = NULL;
    bufferSize_ = 0;
    if (dropped_) {
        nbt_logf("host %s: tap: %lu copies dropped (the application was behind)", app_, dropped_);
        dropped_ = 0;
    }
    if (tooLarge_) {
        nbt_logf("host %s: tap: %lu frames over %u bytes not copied", app_, tooLarge_,
                 static_cast<unsigned>(NBT_TAP_WIRE_FRAME_MAX));
        tooLarge_ = 0;
    }
}

unsigned TapService::watch(struct pollfd *fds, unsigned room) {
    unsigned n = 0;
    for (unsigned i = 0; i < policy_.count && n < room; ++i) {
        fds[n].fd = capture_[i];
        fds[n].events = capture_[i] >= 0 ? POLLIN : 0;
        ++n;
    }
    return n;
}

void TapService::ready(const struct pollfd *fds, unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
        if (fds[i].revents & POLLIN) {
            readRule(i);
        }
    }
}

void TapService::copy(unsigned rule, const uint8_t *frame, size_t size) {
    uint8_t out[NBT_TAP_WIRE_MAX];
    const nbt_tap_rule &r = policy_.rules[rule];
    int n = -1;
    if (r.protocol == NBT_TAP_TCP) {
        if (!tapSegment(frame, size, r.port)) {
            return;
        }
        if (size > NBT_TAP_WIRE_FRAME_MAX) {
            ++tooLarge_;
            return;
        }
        n = nbt_tap_wire_encode(NBT_TAP_FRAME, static_cast<uint8_t>(rule), 0, NULL, 0, frame, size,
                                out, sizeof(out));
    } else {
        uint8_t source[4];
        uint16_t sourcePort = 0;
        const uint8_t *payload = NULL;
        size_t length = 0;
        if (!tapDatagram(frame, size, r.port, source, &sourcePort, &payload, &length) ||
            length > NBT_TAP_WIRE_BODY_MAX) {
            return;
        }
        n = nbt_tap_wire_encode(NBT_TAP_DATAGRAM, static_cast<uint8_t>(rule), 0, source, sourcePort,
                                payload, length, out, sizeof(out));
    }
    if (n > 0 && !tell(out, static_cast<size_t>(n), true)) {
        ++dropped_;
    }
}

void TapService::readRule(unsigned rule) {
    uint8_t out[NBT_TAP_WIRE_MAX];
    if (udp_[rule] && policy_.rules[rule].protocol == NBT_TAP_TCP) {
        // Host tests: each datagram to the port stands for one captured frame.
        uint8_t frame[NBT_TAP_WIRE_FRAME_MAX + 64];
        const ssize_t got = recv(capture_[rule], frame, sizeof(frame), MSG_DONTWAIT);
        if (got > 0) {
            copy(rule, frame, static_cast<size_t>(got));
        }
        return;
    }
    if (udp_[rule]) {
        uint8_t data[NBT_TAP_WIRE_BODY_MAX];
        struct sockaddr_in from;
        socklen_t fromLength = sizeof(from);
        const ssize_t got = recvfrom(capture_[rule], data, sizeof(data), MSG_DONTWAIT,
                                     reinterpret_cast<struct sockaddr *>(&from), &fromLength);
        if (got < 0) {
            return;
        }
        const int n = nbt_tap_wire_encode(NBT_TAP_DATAGRAM, static_cast<uint8_t>(rule), 0,
                                          reinterpret_cast<const uint8_t *>(&from.sin_addr),
                                          ntohs(from.sin_port), data, static_cast<size_t>(got), out,
                                          sizeof(out));
        if (n > 0 && !tell(out, static_cast<size_t>(n), true)) {
            ++dropped_;
        }
        return;
    }
#ifdef __QNX__
    const ssize_t got = read(capture_[rule], buffer_, bufferSize_);
    if (got <= 0) {
        return;
    }
    for (size_t at = 0; at + sizeof(struct bpf_hdr) <= static_cast<size_t>(got);) {
        const struct bpf_hdr *h = reinterpret_cast<const struct bpf_hdr *>(buffer_ + at);
        if (at + h->bh_hdrlen + h->bh_caplen > static_cast<size_t>(got)) {
            break;
        }
        copy(rule, buffer_ + at + h->bh_hdrlen, h->bh_caplen);
        at += BPF_WORDALIGN(h->bh_hdrlen + h->bh_caplen);
    }
#endif
}

} // namespace process
} // namespace nbt
