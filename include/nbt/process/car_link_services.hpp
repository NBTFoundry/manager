// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_CAR_LINK_SERVICES_HPP
#define NBT_PROCESS_CAR_LINK_SERVICES_HPP

/* A host's part of the bridge 1.21 capabilities, each on its own thread for
 * the application's datagram socket (process/channel_thread.hpp):
 *  - `wifi` (docs/wifi-bridge.md): what a phone needs to join the car's
 *    CarPlay hotspot or Wi-Fi Direct group, read when asked;
 *  - `spp` (docs/spp-bridge.md): the head unit's Bluetooth serial links
 *    (/dev/btspp0-7), listed and opened for the application, which gets the
 *    open descriptor;
 *  - `tap` (docs/tap-bridge.md): copies of the UDP datagrams and TCP
 *    segments its policy names, as they pass the head unit's interfaces
 *    (BPF, receive only). */

#include "nbt/process/channel_thread.hpp"
#include "nbt/tap_policy.h"
#include "nbt/wifi_wire.h"

namespace nbt {
namespace process {

/* What the host answers for `network` (NBT_WIFI_HOTSPOT or NBT_WIFI_DIRECT):
 * the interface's address and hardware address, and the credentials the car
 * keeps (the Wi-Fi Direct group as the worker last brought it up, else the
 * car's files). Host tests: NBT_TEST_WIFI_HOTSPOT_IF, NBT_TEST_WIFI_DIRECT_IF
 * name other interfaces, NBT_TEST_CONN_ROOT holds the car's files. */
bool wifiFacts(uint8_t network, nbt_wifi_ap *out);

class WifiService : public ChannelThread {
public:
    ~WifiService();
    bool start(const char *app, int fd);
    void stop();

private:
    void datagram(const uint8_t *data, size_t size);
};

/* The path of link `node` (/dev/btspp<node>; NBT_TEST_SPP_DIR in host tests). */
bool sppNodePath(unsigned node, char *out, size_t size);

class SppService : public ChannelThread {
public:
    ~SppService();
    bool start(const char *app, int fd);
    void stop();

private:
    void datagram(const uint8_t *data, size_t size);
    void answer(uint8_t kind, uint8_t node, uint8_t argument, int descriptor);
};

/* One classic BPF instruction, as struct bpf_insn lays it out. */
struct TapInsn {
    uint16_t code;
    uint8_t jt, jf;
    uint32_t k;
};
static const unsigned kTapFilterLength = 22;
/* The kernel filter for one rule: IPv4 `protocol` (NBT_TAP_UDP or
 * NBT_TAP_TCP) to `port`, unfragmented or the first fragment, untagged or
 * with one VLAN tag. */
void tapFilter(uint8_t protocol, uint16_t port, TapInsn out[kTapFilterLength]);
/* A captured Ethernet frame's UDP datagram: source address, port and
 * payload; false for anything else. */
bool tapDatagram(const uint8_t *frame, size_t size, uint16_t port, uint8_t source[4],
                 uint16_t *sourcePort, const uint8_t **payload, size_t *payloadSize);
/* Whether a captured Ethernet frame holds a whole IPv4 TCP header to
 * `port`. */
bool tapSegment(const uint8_t *frame, size_t size, uint16_t port);

class TapService : public ChannelThread {
public:
    TapService();
    ~TapService();
    bool start(const char *app, const nbt_tap_policy &policy, int fd);
    void stop();

private:
    unsigned watch(struct pollfd *fds, unsigned room);
    void ready(const struct pollfd *fds, unsigned count);
    bool openRule(unsigned rule);
    void readRule(unsigned rule);
    void copy(unsigned rule, const uint8_t *frame, size_t size);

    nbt_tap_policy policy_;
    int capture_[NBT_TAP_POLICY_RULES];
    bool udp_[NBT_TAP_POLICY_RULES]; // host tests: a UDP socket instead of BPF
    uint8_t *buffer_;
    size_t bufferSize_;
    unsigned long dropped_, tooLarge_;
};

} // namespace process
} // namespace nbt

#endif
