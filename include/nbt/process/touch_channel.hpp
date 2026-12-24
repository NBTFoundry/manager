// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_TOUCH_CHANNEL_HPP
#define NBT_PROCESS_TOUCH_CHANNEL_HPP
#include "nbt/core/unique_fd.hpp"
#include "nbt/process/channel_thread.hpp"
#include "nbt/touch/input.hpp"
#include <limits.h>
namespace nbt {
namespace process {
/* An application's touch samples (docs/app-bridge.md, "Touch input"). Whoever
 * owns the touch screen writes frames to the FIFO `touch` in the
 * application's private state folder; its host, which holds the host lock,
 * reads them and passes each on as a datagram of a socket pair.
 *
 * Never a socket with a name: removing one can hang io-pkt, and with it every
 * socket of the head unit, until a restart (0.6.0 to 0.54.0). For the same
 * reason a `touch.sock` those versions left behind is not removed. */
class TouchChannel : private ChannelThread {
public:
    TouchChannel();
    ~TouchChannel();
    bool open(const char *root, const char *app);
    /* The application's end, until spawned(). */
    int fd() const {
        return child_.get();
    }
    /* The application runs. `forwarded`: someone will write to the FIFO. */
    void spawned(bool forwarded);
    void close();

private:
    unsigned watch(struct pollfd *fds, unsigned room) override;
    void ready(const struct pollfd *fds, unsigned count) override;
    void ended() override;
    bool deliver(const uint8_t *bytes, size_t size);

    core::UniqueFd child_, host_;
    core::UniqueFd reader_, writer_; // `writer_`: no end of file between two writers
    char path_[PATH_MAX];
    char name_[49];
    uint8_t pending_[8 * touch::kMaxBytes];
    size_t used_;
};
/* The writing end; none while no host reads. The caller ignores SIGPIPE. */
core::UniqueFd connectTouch(const char *root, const char *app);
/* One encoded frame, whole or not at all (errno: EAGAIN when full, EPIPE when
 * the application no longer reads). */
bool sendTouch(int fd, const uint8_t *bytes, size_t size);
} // namespace process
} // namespace nbt
#endif
