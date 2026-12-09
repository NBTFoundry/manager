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
 * One logical HTTP request at a time. Each DATA frame is answered by one ACK;
 * a side keeps at most a window of them unanswered, which bounds memory. The
 * window is 1 unless the phone asks for more: the id of a session's first
 * OPEN is kWindowOffer | its window (an older manager takes it as any id), and
 * the answer is a HEARTBEAT frame whose id is the window both sides then use. */
class PhoneChannel {
public:
    PhoneChannel();
    void attach(core::UniqueFd stream, const char *target, uint64_t now);
    void close();
    /* Only phones that ask for a window (apps that know the door on USB) are served. */
    void offerOnly(bool only) {
        offerOnly_ = only;
    }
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
    void request();
    void finished(uint64_t now);
    // Frames from the phone wait here, whole, until the request's socket takes them.
    uint8_t rx_[2 * phonewire::kFrame], tx_[phonewire::kFrame];
    uint8_t body_[phonewire::kWindow][phonewire::kPayload];
    uint16_t bodySize_[phonewire::kWindow];
    size_t rxSize_, txSize_, txSent_, bodySent_;
    unsigned bodyHead_, bodyCount_; // the frames waiting in body_, oldest first
    unsigned acks_;                 // frames passed on whose ACK is still to send
    unsigned unacked_;              // DATA frames sent that the phone has not answered
    unsigned window_, grant_;       // grant_: the window still to announce
    uint32_t id_, refusedId_;
    uint64_t lastMs_, peerMs_, openedMs_, bytesIn_, bytesOut_;
    bool inputClosed_;
    bool hello_, helloReply_, requestEnd_, requestShut_, replyEnd_, endSent_;
    bool offerOnly_ = false;
};
} // namespace worker
} // namespace nbt
#endif
