// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_SOMEIP_SERVICE_HPP
#define NBT_PROCESS_SOMEIP_SERVICE_HPP

/* A host's part of capability `someip` (bridge 1.18, docs/someip-bridge.md):
 * on its own thread, it opens the application's links to the car's control
 * units as TCP connections and relays whole SOME/IP messages both ways on
 * the application's socket (include/nbt/someip_wire.h). Only requests its
 * signed policy allows leave the head unit: anything else closes the link.
 * When the application has ended, what it sent before is still delivered
 * (for at most a second), so a last message sent from a signal handler
 * reaches the unit. */

#include "nbt/process/cluster_turn.hpp"
#include "nbt/someip_policy.h"
#include "nbt/someip_wire.h"

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace process {

class SomeipService {
public:
    SomeipService();
    ~SomeipService();
    /* Takes `fd`, the host's end of the application's socket. `turn`: what its
     * writes to the cluster wait for, NULL for nothing. */
    bool start(const char *app, const nbt_someip_policy &policy, int fd, ClusterTurn *turn = NULL);
    void stop();

private:
    SomeipService(const SomeipService &);
    SomeipService &operator=(const SomeipService &);
    struct Link;
    static void *main(void *self);
    void loop();
    /* Whether the datagram may go on now. */
    bool may(const uint8_t *data, size_t size, uint64_t now);
    /* One datagram from the application. */
    void handle(const uint8_t *data, size_t size, uint64_t now);
    void open(unsigned link, const uint8_t *name, size_t size, uint64_t now);
    void send(unsigned link, const uint8_t *message, size_t size);
    void connected(unsigned link);
    bool flush(unsigned link);
    void receive(unsigned link);
    bool deliver(unsigned link);
    /* Ends the link; tells the application `kind` (OPENED or CLOSED) with
     * `reason` and `error` unless kind is 0. */
    void end(unsigned link, uint8_t kind, uint8_t reason, int error);
    void tell(uint8_t kind, unsigned link, uint8_t reason, int error);
    bool unitAddress(unsigned unit, uint32_t *ip, uint16_t *port) const;
    void note(const char *format, ...);
    /* Drains what the application sent before it ended and delivers it. */
    void finish();

    char app_[49];
    nbt_someip_policy policy_;
    int fd_, wake_[2];
    pthread_t thread_;
    bool running_, appGone_;
    Link *links_;
    unsigned notes_;
    ClusterTurn *turn_;
};

} // namespace process
} // namespace nbt

#endif
