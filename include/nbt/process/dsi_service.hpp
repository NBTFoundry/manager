// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_DSI_SERVICE_HPP
#define NBT_PROCESS_DSI_SERVICE_HPP

/* A host's part of capability `dsi` (bridge 1.19, docs/dsi-bridge.md): on its
 * own thread, it opens the application's clients of iDrive DSI services
 * (include/nbt/dsi_wire.h) as clients of the host process
 * (nbt::most::DsiClient, one per service, kept until the process ends) and
 * passes their messages both ways. Only the requests and notifications its
 * signed policy names reach iDrive. Requests the application sent just before
 * it ended still go out (a last deregistration). */

#include "nbt/dsi_policy.h"
#include "nbt/dsi_wire.h"
#include "nbt/process/bt_gap_nbt.hpp"

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace process {

class DsiService {
public:
    struct Service;
    DsiService();
    ~DsiService();
    /* Takes `fd`, the host's end of the application's socket. `library` is the
     * DSI library (NULL: the head unit's). */
    bool start(const char *app, const nbt_dsi_policy &policy, int fd, const char *library);
    void stop();
    /* From a service's connection thread (any time; nothing once stopped). */
    void attached(unsigned client, bool now);
    void message(unsigned client, uint32_t type, uint32_t id, uint32_t sequence,
                 const uint8_t *body, uint32_t size);

private:
    DsiService(const DsiService &);
    DsiService &operator=(const DsiService &);
    static void *main(void *self);
    void loop();
    void handle(const uint8_t *data, size_t size);
    void open(unsigned client, const uint8_t *name, size_t size);
    void send(const nbt_dsi_datagram &d);
    void close(unsigned client);
    bool handleWake();
    void startClient(Service *s, const nbt_dsi_rule &rule);
    uint32_t prepareBtGapSend(Service *s, bool request, const nbt_dsi_datagram &d,
                              bool *needReqSub);
    bool filterBtGapMessage(unsigned client, Service *s, uint32_t *id, const uint8_t **body,
                            uint32_t size, uint8_t mappedErr[4], size_t *zeroPad);
    void drainBtAccepts();
    void logServiceConnect(const uint8_t *body, uint32_t size);
    bool tell(uint8_t kind, unsigned client, uint8_t argument, uint32_t id = 0, uint32_t type = 0,
              uint32_t sequence = 0, const uint8_t *body = NULL, size_t size = 0,
              size_t zeroPad = 0);
    void note(const char *format, ...);

    char app_[49];
    char library_[256];
    nbt_dsi_policy policy_;
    int fd_, wake_[2];
    pthread_t thread_;
    bool running_;
    bool stopping_;
    Service *bound_[NBT_DSI_CLIENTS];
    BtGapNbtState btGap_;
    uint64_t btRegisterMs_, btConnectMs_; // when the last was sent (wireless log)
    unsigned btConnectNode_;              // its btsppN
    unsigned notes_, dropped_;
};

} // namespace process
} // namespace nbt

#endif
