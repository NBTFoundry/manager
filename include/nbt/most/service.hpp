// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MOST_SERVICE_HPP
#define NBT_MOST_SERVICE_HPP

#include "nbt/most/codec.hpp"
#include "nbt/most/controller_feed.hpp"
#include "nbt/most/most_session.hpp"
#include "nbt/most/send_gate.hpp"
#include "nbt/most/tunnel.hpp"

#include <pthread.h>

namespace nbt {
namespace most {

enum PollStatus { PollError = -1, PollIdle = 0 };

class MostService {
public:
    MostService();

    static int socket(int *host, int *app);
    int start(const char *library, const char *app, const nbt_most_policy *rules, int host,
              int controller, bool tunnel);
    PollStatus poll(uint64_t nowMs);
    long prepareClear(uint64_t now, const unsigned char **payload) {
        return session_.prepareSubscription(now, payload, true);
    }
    int fd() const {
        return started_ ? hostFd_ : -1;
    }

    static MostService *shared();
    /* Before the application starts; kept, as `gate` must be, until stop(). */
    void setGate(SendGate *gate);
    void setPaused(bool paused) {
        session_.setPaused(paused);
        controller_.pause(paused);
    }
    void setShown(bool shown) {
        controller_.show(shown);
    }
    void setOpening(bool opening) {
        controller_.opening(opening);
    }
    void onAttached();
    void onDetached();
    void onData(uint32_t id, const unsigned char *data, uint32_t length);

    /* The diagnosis tunnel (include/nbt/most/tunnel.hpp), from any thread,
     * one request at a time: NBT_MOST_TUNNEL_* (include/nbt/most_service.h). */
    bool tunnelReady();
    int tunnelRequest(uint8_t ecu, const uint8_t *uds, size_t size, uint8_t *answer,
                      size_t capacity, size_t *answerSize, int timeoutMs, uint8_t *code);

private:
    void onTunnel(const nbt_most_message &message);
    void deliver(const uint8_t *data, size_t length);
    void setLink(uint8_t value);
    void onClient(const unsigned char *data, uint32_t length);
    void onCommState(const unsigned char *data, uint32_t length);
    void onRegistry(const unsigned char *data, uint32_t length);
    void forward(const nbt_most_message *message, uint8_t flags);
    void onMessage(const unsigned char *data, uint32_t length);
    uint8_t handle(const uint8_t *data, size_t length, uint64_t now);

    MostSession session_;
    ControllerFeed controller_;
    bool started_;
    int hostFd_;
    Joiner joiner_;
    uint8_t record_[NBT_MOST_WIRE_RECORD_MAX];
    uint8_t requestRecord_[NBT_MOST_WIRE_RECORD_MAX + 1];
    size_t waiting_; // the size of the request in there that waits for the gate
    SendGate *volatile gate_;

    // The diagnosis tunnel: requests one at a time, answered on the DSI thread.
    struct TunnelWait {
        bool active;
        uint8_t ecu;
        uint8_t request[kTunnelRequestMax];
        size_t requestSize;
        bool pending; // "still working" since the last look
        int outcome;  // NBT_MOST_TUNNEL_*, or -1 while waiting
        uint8_t code; // the tunnel's refusal
        uint8_t answer[NBT_MOST_WIRE_DATA_MAX];
        size_t answerSize;
    };
    bool tunnel_;
    core::Mutex tunnelLock_;
    pthread_mutex_t waitLock_;
    pthread_cond_t waitCond_;
    TunnelWait wait_;
    unsigned char tunnelPayload_[4 + 32 + kTunnelFrameMax];
};

} // namespace most
} // namespace nbt

#endif
