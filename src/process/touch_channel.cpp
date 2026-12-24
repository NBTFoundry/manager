// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/touch_channel.hpp"
#include "nbt/log.h"
#include "nbt/storage/path_open.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
namespace nbt {
namespace process {
namespace {
const int kRetryMs = 5;
const size_t kHeaderBytes = 12;
const unsigned kRetries = 200; // 1 s: an application that hangs is stopped after 3 s

bool fifoPath(const char *root, const char *app, char *path, size_t size) {
    if (!root || !storage::SafePathOpen::validApp(app) || !strcmp(app, "manager")) {
        return false;
    }
    const int n = snprintf(path, size, "%s/state/%s/touch", root, app);
    return n > 0 && static_cast<size_t>(n) < size;
}

/* The size of the frame with this header (touch::encode), 0: no frame. */
size_t frameSize(const uint8_t *header) {
    return header[0] != 'T' || header[1] != 1 || header[2] > touch::kContacts || header[3]
               ? 0
               : kHeaderBytes + 6u * header[2];
}

/* Opens our own FIFO, nothing else left at that path. */
core::UniqueFd openFifo(const char *path, int mode) {
    core::UniqueFd fd(::open(path, mode | O_NONBLOCK));
    struct stat st;
    if (fd.valid() && (fcntl(fd.get(), F_SETFD, FD_CLOEXEC) == -1 || fstat(fd.get(), &st) ||
                       !S_ISFIFO(st.st_mode) || st.st_uid != geteuid())) {
        fd.reset();
    }
    return fd;
}

bool prepared(int fd) {
    return fcntl(fd, F_SETFD, FD_CLOEXEC) != -1 && fcntl(fd, F_SETFL, O_NONBLOCK) != -1;
}
} // namespace

TouchChannel::TouchChannel()
    : child_(), host_(), reader_(), writer_(), path_(), name_(), pending_(), used_(0) {
}
TouchChannel::~TouchChannel() {
    close();
}
bool TouchChannel::open(const char *root, const char *app) {
    close();
    if (!fifoPath(root, app, path_, sizeof(path_)) || strlen(app) >= sizeof(name_)) {
        path_[0] = 0;
        return false;
    }
    strcpy(name_, app);
    // One left by a host that was killed is empty again: it is used as it is.
    if (mkfifo(path_, 0600) && errno != EEXIST) {
        path_[0] = 0;
        return false;
    }
    reader_ = openFifo(path_, O_RDONLY);
    if (!reader_.valid()) {
        path_[0] = 0; // something else is there: not ours to remove
        return false;
    }
    writer_ = openFifo(path_, O_WRONLY);
    int pair[2];
    if (!writer_.valid() || socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) {
        close();
        return false;
    }
    host_.reset(pair[0]);
    child_.reset(pair[1]);
    if (!prepared(pair[0]) || !prepared(pair[1])) {
        close();
        return false;
    }
    return true;
}
void TouchChannel::spawned(bool forwarded) {
    child_.reset();
    if (!host_.valid()) {
        return;
    }
    if (!forwarded) {
        close();
    } else if (!startThread(name_, host_.release())) {
        nbt_logf("host %s: no touch (errno %d)", name_, errno);
        close();
    }
}
void TouchChannel::close() {
    stopThread();
    ended();
    child_.reset();
    host_.reset();
    if (path_[0]) {
        (void)unlink(path_);
        path_[0] = 0;
    }
}
/* No reader any more: the next frame fails for its writer, which gives the
 * touch screen back to iDrive. */
void TouchChannel::ended() {
    reader_.reset();
    writer_.reset();
    used_ = 0;
}
unsigned TouchChannel::watch(struct pollfd *fds, unsigned room) {
    if (!room || !reader_.valid()) {
        return 0;
    }
    fds[0].fd = reader_.get();
    fds[0].events = POLLIN;
    return 1;
}
void TouchChannel::ready(const struct pollfd *fds, unsigned count) {
    if (!count || !fds[0].revents) {
        return;
    }
    const ssize_t got = read(reader_.get(), pending_ + used_, sizeof(pending_) - used_);
    if (got <= 0) {
        if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
            ended();
        }
        return;
    }
    used_ += static_cast<size_t>(got);
    size_t at = 0;
    while (used_ - at >= kHeaderBytes) {
        const size_t size = frameSize(pending_ + at);
        if (!size) {
            at = used_; // no frame of ours: start again with the next write
            break;
        }
        if (used_ - at < size) {
            break;
        }
        if (!deliver(pending_ + at, size)) {
            ended();
            return;
        }
        at += size;
    }
    used_ -= at;
    memmove(pending_, pending_ + at, used_);
}
/* False when the application no longer takes touch or the host stops. A slow
 * application is waited for: a finger's release must not get lost. */
bool TouchChannel::deliver(const uint8_t *bytes, size_t size) {
    for (unsigned i = 0; i < kRetries; ++i) {
        if (tell(bytes, size, true)) {
            return true;
        }
        if ((errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS) || stopAsked(kRetryMs)) {
            return false;
        }
    }
    return true; // dropped: the gap in the sequence cancels its gesture
}

core::UniqueFd connectTouch(const char *root, const char *app) {
    char path[PATH_MAX];
    return fifoPath(root, app, path, sizeof(path)) ? openFifo(path, O_WRONLY) : core::UniqueFd();
}
bool sendTouch(int fd, const uint8_t *bytes, size_t size) {
    // Below PIPE_BUF: written whole or refused.
    return write(fd, bytes, size) == static_cast<ssize_t>(size);
}
} // namespace process
} // namespace nbt
