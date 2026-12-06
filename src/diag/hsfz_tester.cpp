// SPDX-License-Identifier: MPL-2.0
#include "nbt/diag/hsfz_tester.hpp"

#include "nbt/util.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace diag {
namespace {

enum {
    kDiag = 0x0001,
    kAck = 0x0002,
    kAliveCheck = 0x0012,
    kAliveReply = 0x0013,
    kHeader = 6,
};

void putHeader(uint8_t *out, uint32_t length, uint16_t control) {
    out[0] = static_cast<uint8_t>(length >> 24);
    out[1] = static_cast<uint8_t>(length >> 16);
    out[2] = static_cast<uint8_t>(length >> 8);
    out[3] = static_cast<uint8_t>(length);
    out[4] = static_cast<uint8_t>(control >> 8);
    out[5] = static_cast<uint8_t>(control);
}

int remaining(uint64_t deadline) {
    uint64_t now = 0;
    if (nbt_monotonic_ms(&now) || now >= deadline) {
        return 0;
    }
    return static_cast<int>(deadline - now);
}

uint64_t after(int ms) {
    uint64_t now = 0;
    (void)nbt_monotonic_ms(&now);
    return now + static_cast<uint64_t>(ms > 0 ? ms : 0);
}

} // namespace

bool parseGateway(const char *text, uint32_t *ip, uint16_t *port) {
    unsigned a, b, c, d, p = kHsfzPort;
    char tail = 0;
    if (!text || !ip || !port) {
        return false;
    }
    const int n = sscanf(text, "%u.%u.%u.%u:%u%c", &a, &b, &c, &d, &p, &tail);
    if ((n != 4 && n != 5) || a > 255 || b > 255 || c > 255 || d > 255 || !p || p > 65535) {
        return false;
    }
    *ip = htonl(a << 24 | b << 16 | c << 8 | d);
    *port = static_cast<uint16_t>(p);
    return true;
}

bool gatewayFromFile(const char *path, char *out, size_t size) {
    char text[64];
    uint32_t ip = 0;
    uint16_t port = 0;
    struct stat st; // a plain file: QNX 6.5 has no O_NOFOLLOW
    const int fd = path && !lstat(path, &st) && S_ISREG(st.st_mode) ? open(path, O_RDONLY) : -1;
    if (fd < 0) {
        return false;
    }
    const ssize_t n = read(fd, text, sizeof(text) - 1);
    ::close(fd);
    if (n <= 0) {
        return false;
    }
    text[n] = 0;
    char *start = text + strspn(text, " \t\r\n");
    start[strcspn(start, " \t\r\n")] = 0;
    if (!parseGateway(start, &ip, &port) || strlen(start) >= size) {
        return false;
    }
    memcpy(out, start, strlen(start) + 1);
    return true;
}

HsfzTester::HsfzTester() : fd_(-1), buffer_(), length_(0), consumed_(0) {
}

HsfzTester::~HsfzTester() {
    close();
}

bool HsfzTester::connect(uint32_t ip, uint16_t port, int timeoutMs) {
    close();
    connectError_ = 0;
    if (cancelFd_ >= 0) {
        struct pollfd cancel = {cancelFd_, POLLIN, 0};
        if (poll(&cancel, 1, 0) > 0) {
            connectError_ = ECANCELED;
            return false;
        }
    }
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        connectError_ = errno;
        return false;
    }
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    const int flags = fcntl(fd, F_GETFL);
    sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = ip;
    int error = 0;
    socklen_t size = sizeof(error);
    errno = 0;
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) ||
        (::connect(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) &&
         errno != EINPROGRESS)) {
        connectError_ = errno ? errno : EIO;
    } else {
        const int waited = pollWait(fd, POLLOUT, timeoutMs);
        if (waited != 1) {
            connectError_ = waited < 0 ? errno : ETIMEDOUT;
        } else if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) || error) {
            connectError_ = error ? error : EIO;
        }
    }
    if (connectError_) {
        ::close(fd);
        return false;
    }
    const int on = 1;
    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    fd_ = fd;
    length_ = consumed_ = 0;
    activation_ = -1;
    if (protocol_ == Doip && !activate(timeoutMs)) {
        close();
        connectError_ = ECONNREFUSED;
        return false;
    }
    return true;
}

void HsfzTester::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    length_ = consumed_ = 0;
}

int HsfzTester::pollWait(int fd, short events, int timeoutMs) const {
    if (fd < 0 || timeoutMs < 0) {
        errno = EINVAL;
        return -1;
    }
    for (;;) {
        struct pollfd ready[2] = {{fd, events, 0}, {cancelFd_, POLLIN, 0}};
        const nfds_t count = cancelFd_ >= 0 ? 2 : 1;
        const int n = poll(ready, count, timeoutMs);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return n;
        }
        if (cancelFd_ >= 0 && (ready[1].revents & (POLLIN | POLLERR | POLLHUP | POLLNVAL))) {
            errno = ECANCELED;
            return -1;
        }
        if (ready[0].revents) {
            return 1;
        }
        errno = EIO;
        return -1;
    }
}

bool HsfzTester::sendAll(const uint8_t *data, size_t size) {
    const uint64_t deadline = after(1000);
    while (size) {
        const ssize_t n = send(fd_, data, size, 0);
        if (n > 0) {
            data += n;
            size -= static_cast<size_t>(n);
            continue;
        }
        const int left = remaining(deadline);
        if (n < 0 && errno == EINTR && left > 0) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && left > 0 &&
            pollWait(fd_, POLLOUT, left) == 1) {
            continue;
        }
        return false;
    }
    return true;
}

bool HsfzTester::fill(int timeoutMs) {
    const int ready = pollWait(fd_, POLLIN, timeoutMs);
    if (ready <= 0) {
        return ready == 0;
    }
    if (consumed_) {
        memmove(buffer_, buffer_ + consumed_, length_ - consumed_);
        length_ -= consumed_;
        consumed_ = 0;
    }
    if (length_ == sizeof(buffer_)) {
        return false; // a frame larger than any we take
    }
    const ssize_t n = recv(fd_, buffer_ + length_, sizeof(buffer_) - length_, 0);
    if (n > 0) {
        length_ += static_cast<size_t>(n);
        return true;
    }
    return n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR);
}

bool HsfzTester::nextFrame(uint16_t *control, const uint8_t **payload, size_t *size) {
    const size_t available = length_ - consumed_;
    if (available < kHeader) {
        return false;
    }
    const uint8_t *p = buffer_ + consumed_;
    const uint32_t length = static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 |
                            static_cast<uint32_t>(p[2]) << 8 | p[3];
    if (length > kHsfzFrameMax - kHeader || available < kHeader + length) {
        return false;
    }
    *control = static_cast<uint16_t>(p[4] << 8 | p[5]);
    *payload = p + kHeader;
    *size = length;
    consumed_ += kHeader + length;
    return true;
}

HsfzTester::Result HsfzTester::request(uint8_t ecu, const uint8_t *uds, size_t size,
                                       uint8_t *answer, size_t capacity, size_t *answerSize,
                                       int timeoutMs) {
    *answerSize = 0;
    refusal_ = 0;
    if (protocol_ == Doip) {
        return requestDoip(ecu, uds, size, answer, capacity, answerSize, timeoutMs);
    }
    uint8_t frame[kHsfzFrameMax];
    if (fd_ < 0 || !uds || !size || size + 2 > kHsfzFrameMax - kHeader) {
        return Broken;
    }
    putHeader(frame, static_cast<uint32_t>(size + 2), kDiag);
    frame[6] = tester_;
    frame[7] = ecu;
    memcpy(frame + 8, uds, size);
    if (!sendAll(frame, kHeader + 2 + size)) {
        return Broken;
    }
    uint64_t deadline = after(timeoutMs);
    int pending = 0;
    for (;;) {
        uint16_t control = 0;
        const uint8_t *payload = NULL;
        size_t length = 0;
        while (nextFrame(&control, &payload, &length)) {
            if (control == kAliveCheck) {
                uint8_t reply[kHeader + 2];
                putHeader(reply, 2, kAliveReply);
                reply[6] = 0x00;
                reply[7] = tester_;
                if (!sendAll(reply, sizeof(reply))) {
                    return Broken;
                }
            } else if ((control >= 0x0040 && control <= 0x0045) || control == 0x00FF) {
                refusal_ = control; // bad tester, control, format, target, size, not ready
                return Refused;
            } else if (control == kDiag && length >= 3 && payload[0] == ecu &&
                       payload[1] == tester_) {
                const uint8_t *reply = payload + 2;
                const size_t n = length - 2;
                if (n >= 3 && reply[0] == 0x7F && reply[1] == uds[0] && reply[2] == 0x78 &&
                    pending < 5) {
                    ++pending;
                    deadline = after(timeoutMs);
                    continue;
                }
                // Ours: the positive answer, or a negative one for our service;
                // anything else answers an earlier request that timed out.
                if (reply[0] == (uds[0] | 0x40) ||
                    (n >= 2 && reply[0] == 0x7F && reply[1] == uds[0])) {
                    const size_t copy = n < capacity ? n : capacity;
                    memcpy(answer, reply, copy);
                    *answerSize = copy;
                    return Ok;
                }
            }
            // Acknowledgements (0x0002) and anything else: skipped.
        }
        const int left = remaining(deadline);
        if (!left) {
            return Timeout;
        }
        if (!fill(left)) {
            return Broken;
        }
    }
}

} // namespace diag
} // namespace nbt
