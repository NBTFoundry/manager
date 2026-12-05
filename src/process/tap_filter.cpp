// SPDX-License-Identifier: MPL-2.0
// Capability `tap` (bridge 1.21, docs/tap-bridge.md): the kernel filter of a
// rule and the host's own check of each frame it passed.
#include "nbt/process/car_link_services.hpp"

#include <string.h>

namespace nbt {
namespace process {

namespace {

// Classic BPF opcodes (net/bpf.h's values, so the filter builds anywhere).
const uint16_t kLdH = 0x28;    // A = half word at k
const uint16_t kLdB = 0x30;    // A = byte at k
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

// The IPv4 checks at `ip` (14, or 18 behind a VLAN tag): `protocol`, not a
// later fragment, destination `port` (UDP's and TCP's headers both start with
// the two ports). Seven instructions; each jump lands on `accept` or
// `reject`, given as their index.
void ipv4Port(TapInsn *out, unsigned at, uint32_t ip, uint8_t protocol, uint16_t port,
              unsigned accept, unsigned reject) {
    out[at] = insn(kLdB, ip + 9); // protocol
    out[at + 1] = insn(kJeq, protocol, 0, static_cast<uint8_t>(reject - (at + 2)));
    out[at + 2] = insn(kLdH, ip + 6); // flags and fragment offset
    out[at + 3] = insn(kJset, 0x1fff, static_cast<uint8_t>(reject - (at + 4)), 0);
    out[at + 4] = insn(kLdXMsh, ip);
    out[at + 5] = insn(kLdHInd, ip + 2); // the destination port
    out[at + 6] = insn(kJeq, port, static_cast<uint8_t>(accept - (at + 7)),
                       static_cast<uint8_t>(reject - (at + 7)));
}

// An Ethernet frame (VLAN tag or not) carrying a whole first IPv4 fragment of
// `protocol`: where its IPv4 header starts, its length and the packet's.
bool ipv4Packet(const uint8_t *frame, size_t size, uint8_t protocol, size_t *ip, size_t *header,
                size_t *total) {
    if (size < 14) {
        return false;
    }
    *ip = 14;
    uint16_t type = static_cast<uint16_t>(frame[12] << 8 | frame[13]);
    if (type == 0x8100 && size >= 18) {
        type = static_cast<uint16_t>(frame[16] << 8 | frame[17]);
        *ip = 18;
    }
    const size_t at = *ip;
    if (type != 0x0800 || size < at + 20 || (frame[at] >> 4) != 4 || frame[at + 9] != protocol ||
        ((frame[at + 6] << 8 | frame[at + 7]) & 0x1fff)) {
        return false;
    }
    *header = static_cast<size_t>(frame[at] & 0x0f) * 4;
    *total = static_cast<size_t>(frame[at + 2] << 8 | frame[at + 3]);
    return *header >= 20;
}

} // namespace

void tapFilter(uint8_t protocol, uint16_t port, TapInsn out[kTapFilterLength]) {
    const unsigned accept = 20, reject = 21;
    out[0] = insn(kLdH, 12); // ethertype
    out[1] = insn(kJeq, 0x0800, 0, 7);
    ipv4Port(out, 2, 14, protocol, port, accept, reject);              // 2-8
    out[9] = insn(kJeq, 0x8100, 0, static_cast<uint8_t>(reject - 10)); // A: still the ethertype
    out[10] = insn(kLdH, 16);                                          // behind the tag
    out[11] = insn(kJeq, 0x0800, 0, static_cast<uint8_t>(reject - 12));
    ipv4Port(out, 12, 18, protocol, port, accept, reject); // 12-18
    out[19] = insn(kRet, 0);                               // not reached
    out[accept] = insn(kRet, 0xffff);
    out[reject] = insn(kRet, 0);
}

bool tapDatagram(const uint8_t *frame, size_t size, uint16_t port, uint8_t source[4],
                 uint16_t *sourcePort, const uint8_t **payload, size_t *payloadSize) {
    size_t ip = 0, header = 0, total = 0;
    if (!ipv4Packet(frame, size, 17, &ip, &header, &total) || total < header + 8 ||
        size < ip + total) {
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

bool tapSegment(const uint8_t *frame, size_t size, uint16_t port) {
    size_t ip = 0, header = 0, total = 0;
    if (!ipv4Packet(frame, size, 6, &ip, &header, &total) || total < header + 20 ||
        size < ip + header + 20) {
        return false;
    }
    const uint8_t *tcp = frame + ip + header;
    const size_t offset = static_cast<size_t>(tcp[12] >> 4) * 4;
    return (tcp[2] << 8 | tcp[3]) == port && offset >= 20 && header + offset <= total;
}

} // namespace process
} // namespace nbt
