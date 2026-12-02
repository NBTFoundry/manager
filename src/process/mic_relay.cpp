// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/mic_relay.hpp"
#include "nbt/log.h"
#include "nbt/mic_wire.h"
#include "nbt/process/audio_mixer.hpp"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
namespace nbt {
namespace process {
namespace {
enum { kRetryMs = 5000 };
// A connection to the mixer there, greeted "NBTMIXM", non-blocking; -1.
int reachMixer(const char *address) {
    char host[32];
    const char *colon = strrchr(address, ':');
    struct sockaddr_in where;
    if (!colon || static_cast<size_t>(colon - address) >= sizeof(host)) {
        return -1;
    }
    memcpy(host, address, static_cast<size_t>(colon - address));
    host[colon - address] = 0;
    memset(&where, 0, sizeof(where));
    where.sin_family = AF_INET;
    where.sin_port = htons(static_cast<uint16_t>(atoi(colon + 1)));
    const int fd = inet_aton(host, &where.sin_addr) ? socket(AF_INET, SOCK_STREAM, 0) : -1;
    if (fd < 0) {
        return -1;
    }
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) || // loopback: connect does not wait
        ::connect(fd, reinterpret_cast<struct sockaddr *>(&where), sizeof(where)) ||
        ::send(fd, "NBTMIXM\n", 8, MSG_NOSIGNAL) != 8 || fcntl(fd, F_SETFL, O_NONBLOCK)) {
        ::close(fd);
        return -1;
    }
    return fd;
}
const char *reasonText(uint8_t reason) {
    return reason == NBT_MIC_OFF_NOT_SHOWN     ? "not on screen"
           : reason == NBT_MIC_OFF_UNAVAILABLE ? "no microphone"
                                               : "let go";
}
} // namespace
MicRelay::MicRelay()
    : app_(), mixer_(), name_(""), wanted_(false), shown_(false), failed_(false), rate_(0),
      retryMs_(0), sentOn_(0), sentReason_(NBT_MIC_OFF_NOT_ASKED), sequence_(0), dropped_(0),
      lineHave_(0), have_(0) {
}
bool MicRelay::open(const char *app, int *child) {
    close();
    int pair[2] = {-1, -1};
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) {
        return false;
    }
    if (fcntl(pair[0], F_SETFD, FD_CLOEXEC) || fcntl(pair[0], F_SETFL, O_NONBLOCK)) {
        ::close(pair[0]);
        ::close(pair[1]);
        return false;
    }
    app_.reset(pair[0]);
    *child = pair[1];
    name_ = app ? app : "";
    return true;
}
void MicRelay::close() {
    if (mixer_.valid()) {
        nbt_logf("host %s: microphone off (stopped)", name_);
    }
    mixer_.reset();
    app_.reset();
    wanted_ = shown_ = failed_ = false;
    rate_ = 0;
    sentOn_ = 0;
    sentReason_ = NBT_MIC_OFF_NOT_ASKED;
    lineHave_ = have_ = 0;
}
void MicRelay::setShown(bool shown) {
    shown_ = shown;
}
bool MicRelay::send(uint8_t on, uint8_t reason, const uint8_t *pcm, size_t samples) {
    uint8_t datagram[NBT_MIC_WIRE_MAX];
    nbt_mic_wire_header h;
    memset(&h, 0, sizeof(h));
    h.on = on;
    h.reason = on ? 0 : reason;
    h.rate = on ? static_cast<uint16_t>(rate_) : 0;
    h.samples = static_cast<uint16_t>(samples);
    h.sequence = sequence_;
    if (nbt_mic_wire_encode(&h, datagram, sizeof(datagram)) < 0) {
        return false;
    }
    if (samples) {
        memcpy(datagram + NBT_MIC_WIRE_HEADER_SIZE, pcm, 2u * samples);
    }
    const size_t size = NBT_MIC_WIRE_HEADER_SIZE + 2u * samples;
    ssize_t n;
    do {
        n = ::send(app_.get(), datagram, size, MSG_DONTWAIT | MSG_NOSIGNAL);
    } while (n < 0 && errno == EINTR);
    if (n != static_cast<ssize_t>(size)) {
        return false;
    }
    ++sequence_;
    return true;
}
// The state the application should see, sent when it changed.
void MicRelay::report() {
    const uint8_t on = mixer_.valid() && rate_ ? 1 : 0;
    uint8_t reason = 0;
    if (!on) {
        if (!wanted_) {
            reason = NBT_MIC_OFF_NOT_ASKED;
        } else if (!shown_) {
            reason = NBT_MIC_OFF_NOT_SHOWN;
        } else if (failed_) {
            reason = NBT_MIC_OFF_UNAVAILABLE;
        } else {
            return; // connecting: the mixer's answer decides
        }
    }
    if (on == sentOn_ && reason == sentReason_) {
        return;
    }
    if (!send(on, reason, NULL, 0)) {
        return; // the application's queue is full: next time
    }
    if (on) {
        nbt_logf("host %s: microphone on (%u Hz)", name_, rate_);
    } else if (sentOn_) {
        nbt_logf("host %s: microphone off (%s; %u parts lost)", name_, reasonText(reason),
                 dropped_);
    }
    sentOn_ = on;
    sentReason_ = reason;
}
void MicRelay::readRequests() {
    uint8_t bytes[NBT_MIC_WIRE_REQUEST_SIZE + 1];
    for (;;) {
        const ssize_t n = recv(app_.get(), bytes, sizeof(bytes), MSG_DONTWAIT);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return; // nothing more (a closed end reads as nothing on a pair)
        }
        int on = 0;
        if (nbt_mic_wire_request_decode(bytes, static_cast<size_t>(n), &on)) {
            nbt_logf("host %s: malformed microphone request ignored", name_);
            continue;
        }
        if ((on != 0) != wanted_) {
            failed_ = false; // asked anew: tried at once
            retryMs_ = 0;
        }
        wanted_ = on != 0;
    }
}
void MicRelay::connect(uint64_t nowMs) {
    const int fd = reachMixer(mixerAddress());
    if (fd < 0) {
        lost(nowMs);
        return;
    }
    mixer_.reset(fd);
    rate_ = 0;
    lineHave_ = have_ = 0;
    dropped_ = 0;
}
// The mixer gone, refused or not there: off, asked again later.
void MicRelay::lost(uint64_t nowMs) {
    if (!failed_) {
        nbt_logf("host %s: no microphone (the mixer does not record); asked again every %u s",
                 name_, kRetryMs / 1000u);
    }
    mixer_.reset();
    rate_ = 0;
    failed_ = true;
    retryMs_ = nowMs + kRetryMs;
}
void MicRelay::forward(const uint8_t *pcm, size_t bytes) {
    for (size_t at = 0; at + 1 < bytes;) {
        size_t samples = (bytes - at) / 2;
        if (samples > NBT_MIC_WIRE_SAMPLES_MAX) {
            samples = NBT_MIC_WIRE_SAMPLES_MAX;
        }
        if (!send(1, 0, pcm + at, samples)) {
            ++dropped_; // the application is late: this part is lost
        }
        at += 2 * samples;
    }
}
void MicRelay::readMixer(uint64_t nowMs) {
    while (mixer_.valid()) {
        if (!rate_) { // "NBTMIXM <rate>\n"
            char c = 0;
            const ssize_t n = recv(mixer_.get(), &c, 1, 0);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                return;
            }
            if (n <= 0 || lineHave_ + 1 >= sizeof(line_)) {
                return lost(nowMs);
            }
            line_[lineHave_++] = c;
            if (c != '\n') {
                continue;
            }
            line_[lineHave_] = 0;
            unsigned rate = 0;
            if (sscanf(line_, "NBTMIXM %u\n", &rate) != 1 || rate < 8000 || rate > 48000) {
                return lost(nowMs); // "NBTMIXM 0": no microphone
            }
            rate_ = rate;
            failed_ = false;
            continue;
        }
        const size_t declared = have_ >= 4 ? static_cast<size_t>(record_[2] | record_[3] << 8) : 0;
        if (4 + declared > sizeof(record_)) {
            return lost(nowMs);
        }
        const size_t want = have_ < 4 ? 4 - have_ : 4 + declared - have_;
        if (want) {
            const ssize_t n = recv(mixer_.get(), record_ + have_, want, 0);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                return;
            }
            if (n <= 0) {
                return lost(nowMs);
            }
            have_ += static_cast<size_t>(n);
        }
        const size_t length = have_ >= 4 ? static_cast<size_t>(record_[2] | record_[3] << 8) : 0;
        if (have_ < 4 || have_ < 4 + length) {
            continue;
        }
        have_ = 0;
        if (record_[0] == 'M') {
            report(); // on, before the first samples
            forward(record_ + 4, length);
        }
    }
}
void MicRelay::poll(uint64_t nowMs) {
    if (!app_.valid()) {
        return;
    }
    readRequests();
    const bool want = wanted_ && shown_;
    if (!want && mixer_.valid()) {
        mixer_.reset();
        rate_ = 0;
    }
    if (want && !mixer_.valid() && nowMs >= retryMs_) {
        connect(nowMs);
    }
    if (mixer_.valid()) {
        readMixer(nowMs);
    }
    report();
}
} // namespace process
} // namespace nbt
