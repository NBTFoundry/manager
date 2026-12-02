// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_MIC_RELAY_HPP
#define NBT_PROCESS_MIC_RELAY_HPP
/* Capability `mic` (bridge 1.16, include/nbt/mic_wire.h): the host relays
 * the car's microphone to its application while the application asks for it
 * and is on screen. The mixer records it (the SDK's "NBTMIXM",
 * docs/audio-mixer.md) only while the host is connected: the microphone is
 * closed whenever the application is not on screen. */
#include "nbt/core/unique_fd.hpp"
#include <stddef.h>
#include <stdint.h>
namespace nbt {
namespace process {
class MicRelay {
public:
    MicRelay();
    /* The socket pair: the application's end into *child, kept by the caller
     * until the application is spawned. */
    bool open(const char *app, int *child);
    void close();
    bool active() const {
        return app_.valid();
    }
    void setShown(bool shown);
    /* For the host's poll: the application's end and the mixer's connection
     * (-1 when none). */
    int appFd() const {
        return app_.get();
    }
    int mixerFd() const {
        return mixer_.get();
    }
    /* Reads the requests and the mixer; connects or disconnects. */
    void poll(uint64_t nowMs);

private:
    MicRelay(const MicRelay &);
    MicRelay &operator=(const MicRelay &);
    void readRequests();
    void connect(uint64_t nowMs);
    void readMixer(uint64_t nowMs);
    void lost(uint64_t nowMs);
    void forward(const uint8_t *pcm, size_t bytes);
    void report();
    bool send(uint8_t on, uint8_t reason, const uint8_t *pcm, size_t samples);

    core::UniqueFd app_, mixer_;
    const char *name_;
    bool wanted_, shown_, failed_;
    unsigned rate_; // the mixer's answer: 0 while it is awaited
    uint64_t retryMs_;
    uint8_t sentOn_, sentReason_;
    uint32_t sequence_;
    unsigned dropped_;
    char line_[24];
    size_t lineHave_;
    uint8_t record_[4 + 4096];
    size_t have_;
};
} // namespace process
} // namespace nbt
#endif
