// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MIC_INPUT_HPP
#define NBT_MIC_INPUT_HPP
#include "nbt/mic_wire.h"
namespace nbt {
namespace mic {
/* Application-side reader for capability `mic` (portable C++11, no
 * allocation): asks for the microphone on NBT_MIC_FD and reads what comes. */
class Input {
public:
    Input();
    /* Asks for the microphone (on) or lets it go. False when the request was
     * not sent (the descriptor failed, or its queue is full). */
    static bool request(int fd, bool on);
    /* One datagram: false when malformed (ignored). Its samples into
     * `samples` (at most `max`, aligned), their count in *count. */
    bool feed(const uint8_t *data, size_t size, int16_t *samples, size_t max, size_t *count);
    /* Reads every datagram pending on the non-blocking descriptor, calling
     * `deliver` for each one with samples. False once the descriptor failed
     * (the microphone is then off). */
    typedef void (*Delivery)(void *context, const int16_t *samples, size_t count, unsigned rate);
    bool poll(int fd, Delivery deliver, void *context);
    /* As the last state said. */
    bool on() const {
        return on_;
    }
    unsigned rate() const {
        return rate_;
    }
    unsigned reason() const {
        return reason_;
    }
    /* Datagrams missed (a gap in their sequence) since the start. */
    uint32_t lost() const {
        return lost_;
    }

private:
    uint32_t next_, lost_;
    unsigned rate_, reason_;
    bool on_, sequenced_;
};
} // namespace mic
} // namespace nbt
#endif
