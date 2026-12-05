// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_CHANNEL_HPP
#define NBT_WORKER_PHONE_CHANNEL_HPP
#include "nbt/core/unique_fd.hpp"
#include "nbt/worker/phone_wire.hpp"
#include <sys/select.h>
namespace nbt {
namespace worker {
class WebServer;
/* An established byte stream, regardless of which platform dialled/accepted it.
 * One logical HTTP request at a time; stop-and-wait DATA credits bound memory. */
class PhoneChannel {
public:
    PhoneChannel();
    void attach(core::UniqueFd stream, const char *target, uint64_t now);
    void close();
    bool ready() const {
        return stream_.valid() && hello_;
    }
    bool active() const {
        return stream_.valid();
    }
    void sets(fd_set *readers, fd_set *writers, int *highest);
    void poll(WebServer &web, uint64_t now);

private:
    void drop(const char *reason, int code = 0);
    bool frame(WebServer &web, const phonewire::Frame &f, uint64_t now);
    void queue(uint8_t kind, const uint8_t *data = NULL, size_t size = 0);
    core::UniqueFd stream_, request_;
    char target_[64];
    uint8_t rx_[phonewire::kFrame], tx_[phonewire::kFrame], body_[phonewire::kPayload];
    size_t rxSize_, txSize_, txSent_, bodySize_, bodySent_;
    uint32_t id_, refusedId_;
    uint64_t lastMs_, peerMs_;
    bool inputClosed_;
    bool hello_, helloReply_, ack_, waitingAck_, requestEnd_, replyEnd_, endSent_;
};
} // namespace worker
} // namespace nbt
#endif
