// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_CHANNEL_THREAD_HPP
#define NBT_PROCESS_CHANNEL_THREAD_HPP

/* The thread a host runs for one application channel (an AF_UNIX datagram
 * socket): it waits on the channel and on descriptors of the service's own,
 * and hands each datagram the application sent to the service. Used by the
 * bridge 1.21 services (`wifi`, `spp`, `tap`) and 1.22's `capture`. A service stops the thread in
 * its own destructor, before its members go. */

#include <poll.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace process {

class ChannelThread {
public:
    ChannelThread();
    virtual ~ChannelThread();
    /* Takes `fd`, the host's end of the application's channel. */
    bool startThread(const char *app, int fd);
    void stopThread();

protected:
    static const unsigned kWatchMax = 8;
    /* The service's own descriptors to wait on as well (at most `room`). */
    virtual unsigned watch(struct pollfd *fds, unsigned room) {
        (void)fds;
        (void)room;
        return 0;
    }
    /* After a wait: the service's descriptors as watch() listed them. */
    virtual void ready(const struct pollfd *fds, unsigned count) {
        (void)fds;
        (void)count;
    }
    /* One datagram from the application. */
    virtual void datagram(const uint8_t *data, size_t size) {
        (void)data;
        (void)size;
    }
    /* The thread ends: asked to, or the application closed its end. */
    virtual void ended() {
    }
    /* Waits up to `ms` within a callback; true once the thread is to stop. */
    bool stopAsked(int ms);
    /* Sends one datagram to the application; false when it is gone or, with
     * `drop`, too slow to take it now. */
    bool tell(const uint8_t *data, size_t size, bool drop = false);
    /* The same with `descriptor` passed along (SCM_RIGHTS; the caller keeps
     * its own and closes it). */
    bool hand(const uint8_t *data, size_t size, int descriptor);

    char app_[49];
    int fd_;

private:
    ChannelThread(const ChannelThread &);
    ChannelThread &operator=(const ChannelThread &);
    static void *main(void *self);
    void loop();

    int wake_[2];
    pthread_t thread_;
    bool running_;
};

} // namespace process
} // namespace nbt

#endif
