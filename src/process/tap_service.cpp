// SPDX-License-Identifier: MPL-2.0
// Capability `tap` (bridge 1.21, docs/tap-bridge.md): a receive-only BPF
// descriptor per rule, its kernel filter passing only that rule's UDP
// datagrams; nothing is ever sent on the car's network.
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

// Classic BPF opcodes (net/bpf.h's values, so the filter builds anywhere).
const uint16_t kLdH = 0x28;   // A = half word at k
const uint16_t kLdB = 0x30;   // A = byte at k
const uint16_t kLdXMsh = 0xb1; // X = 4 * (byte at k & 0xf)
const uint16_t kLdHInd = 0x48; // A = half word at X + k
const uint16_t kJeq = 0x15;
const uint16_t kJset = 0x45;
const uint16_t kRet = 0x06;

TapInsn insn(uint16_t code, uint32_t k, uint8_t jt = 0, uint8_t jf = 0) {
    TapInsn i;
    i.code = code;
    i.jt = jt;
    i.jf = jf;
    i.k = k;
    return i;
}

// The IPv4 checks at `ip` (14, or 18 behind a VLAN tag): UDP, not a later
// fragment, destination `port`. Seven instructions; each jump lands on
// `accept` or `reject`, given as their index.
void ipv4Udp(TapInsn *out, unsigned at, uint32_t ip, uint16_t port, unsigned accept,
             unsigned reject) {
    out[at] = insn(kLdB, ip + 9); // protocol
    out[at + 1] = insn(kJeq, 17, 0, static_cast<uint8_t>(reject - (at + 2)));
    out[at + 2] = insn(kLdH, ip + 6); // flags and fragment offset
    out[at + 3] = insn(kJset, 0x1fff, static_cast<uint8_t>(reject - (at + 4)), 0);
    out[at + 4] = insn(kLdXMsh, ip);
    out[at + 5] = insn(kLdHInd, ip + 2); // the UDP header's destination port
    out[at + 6] = insn(kJeq, port, static_cast<uint8_t>(accept - (at + 7)),
                       static_cast<uint8_t>(reject - (at + 7)));
}

bool testUdp() {
#ifdef NBT_TESTING
    const char *e = getenv("NBT_TEST_TAP_UDP");
    return e && e[0] == '1';
#else
    return false;
#endif
}

} // namespace

void tapFilter(uint16_t port, TapInsn out[kTapFilterLength]) {
    const unsigned accept = 20, reject = 21;
    out[0] = insn(kLdH, 12); // ethertype
    out[1] = insn(kJeq, 0x0800, 0, 7);
    ipv4Udp(out, 2, 14, port, accept, reject); // 2-8
    out[9] = insn(kJeq, 0x8100, 0, static_cast<uint8_t>(reject - 10)); // A: still the ethertype
    out[10] = insn(kLdH, 16);                                           // behind the tag
    out[11] = insn(kJeq, 0x0800, 0, static_cast<uint8_t>(reject - 12));
    ipv4Udp(out, 12, 18, port, accept, reject); // 12-18
    out[19] = insn(kRet, 0);                    // not reached
    out[accept] = insn(kRet, 0xffff);
    out[reject] = insn(kRet, 0);
}

bool tapDatagram(const uint8_t *frame, size_t size, uint16_t port, uint8_t source[4],
                 uint16_t *sourcePort, const uint8_t **payload, size_t *payloadSize) {
    if (size < 14) {
        return false;
    }
    size_t ip = 14;
    uint16_t type = static_cast<uint16_t>(frame[12] << 8 | frame[13]);
    if (type == 0x8100 && size >= 18) {
        type = static_cast<uint16_t>(frame[16] << 8 | frame[17]);
        ip = 18;
    }
    if (type != 0x0800 || size < ip + 20 || (frame[ip] >> 4) != 4 || frame[ip + 9] != 17 ||
        ((frame[ip + 6] << 8 | frame[ip + 7]) & 0x1fff)) {
        return false;
    }
    const size_t header = static_cast<size_t>(frame[ip] & 0x0f) * 4;
    const size_t total = static_cast<size_t>(frame[ip + 2] << 8 | frame[ip + 3]);
    if (header < 20 || total < header + 8 || size < ip + total) {
        return false;
    }
    const uint8_t *udp = frame + ip + header;
    const size_t udpLength = static_cast<size_t>(udp[4] << 8 | udp[5]);
    if ((udp[2] << 8 | udp[3]) != port || udpLength < 8 || udpLength > total - header) {
        return false;
    }
    memcpy(source, frame + ip + 12, 4);
    *sourcePort = static_cast<uint16_t>(udp[0] << 8 | udp[1]);
    *payload = udp + 8;
    *payloadSize = udpLength - 8;
    return true;
}

TapService::TapService() : policy_(), buffer_(NULL), bufferSize_(0), dropped_(0) {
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
    tapFilter(r.port, filter);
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
    dropped_ = 0;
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
            nbt_logf("host %s: tap udp:%u@%s off (errno %d)", app_,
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

void TapService::readRule(unsigned rule) {
    uint8_t out[NBT_TAP_WIRE_MAX];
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
                                          ntohs(from.sin_port), data, static_cast<size_t>(got),
                                          out, sizeof(out));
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
        uint8_t source[4];
        uint16_t sourcePort = 0;
        const uint8_t *payload = NULL;
        size_t size = 0;
        if (tapDatagram(buffer_ + at + h->bh_hdrlen, h->bh_caplen, policy_.rules[rule].port,
                        source, &sourcePort, &payload, &size) &&
            size <= NBT_TAP_WIRE_BODY_MAX) {
            const int n = nbt_tap_wire_encode(NBT_TAP_DATAGRAM, static_cast<uint8_t>(rule), 0,
                                              source, sourcePort, payload, size, out, sizeof(out));
            if (n > 0 && !tell(out, static_cast<size_t>(n), true)) {
                ++dropped_;
            }
        }
        at += BPF_WORDALIGN(h->bh_hdrlen + h->bh_caplen);
    }
#endif
}

} // namespace process
} // namespace nbt
