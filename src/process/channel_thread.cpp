// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/channel_thread.hpp"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

namespace nbt {
namespace process {

ChannelThread::ChannelThread() : app_(), fd_(-1), thread_(), running_(false) {
    wake_[0] = wake_[1] = -1;
}

ChannelThread::~ChannelThread() {
    stopThread();
}

bool ChannelThread::startThread(const char *app, int fd) {
    stopThread();
    if (!app || strlen(app) >= sizeof(app_) || fd < 0 || pipe(wake_)) {
        if (fd >= 0) {
            close(fd);
        }
        return false;
    }
    memcpy(app_, app, strlen(app) + 1);
    fd_ = fd;
    (void)fcntl(fd_, F_SETFD, FD_CLOEXEC);
    (void)fcntl(wake_[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(wake_[1], F_SETFD, FD_CLOEXEC);
    // The host's signals stay with its loop.
    sigset_t all, previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    running_ = pthread_create(&thread_, NULL, &ChannelThread::main, this) == 0;
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    if (!running_) {
        close(wake_[0]);
        close(wake_[1]);
        wake_[0] = wake_[1] = -1;
        close(fd_);
        fd_ = -1;
    }
    return running_;
}

void ChannelThread::stopThread() {
    if (running_) {
        const char byte = 0;
        if (write(wake_[1], &byte, 1) != 1) {
            // The thread also ends when the application's end closes.
        }
        pthread_join(thread_, NULL);
        running_ = false;
    }
    for (unsigned i = 0; i < 2; ++i) {
        if (wake_[i] >= 0) {
            close(wake_[i]);
            wake_[i] = -1;
        }
    }
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
}

bool ChannelThread::tell(const uint8_t *data, size_t size, bool drop) {
    for (;;) {
        const ssize_t sent = send(fd_, data, size, drop ? MSG_DONTWAIT : 0);
        if (sent == static_cast<ssize_t>(size)) {
            return true;
        }
        if (sent < 0 && errno == EINTR) {
            continue;
        }
        return false;
    }
}

bool ChannelThread::hand(const uint8_t *data, size_t size, int descriptor) {
    struct iovec part = {const_cast<uint8_t *>(data), size};
    // QNX computes CMSG_SPACE at run time (__cmsg_alignbytes()): a fixed room, its use checked.
    union {
        struct cmsghdr header;
        char room[64];
    } control;
    memset(&control, 0, sizeof(control));
    const size_t space = CMSG_SPACE(sizeof(int));
    if (space > sizeof(control.room)) {
        errno = EMSGSIZE;
        return false;
    }
    struct msghdr message;
    memset(&message, 0, sizeof(message));
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    message.msg_control = control.room;
    // io-pkt (NetBSD 4) refuses SCM_RIGHTS unless msg_controllen equals the one
    // header's cmsg_len (EINVAL): on the car CMSG_SPACE is larger (alignment 7),
    // so every SPP link and capture copy failed with errno 22.
    message.msg_controllen = CMSG_LEN(sizeof(int));
    struct cmsghdr *c = CMSG_FIRSTHDR(&message);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &descriptor, sizeof(int));
    ssize_t sent;
    do {
        sent = sendmsg(fd_, &message, 0);
    } while (sent < 0 && errno == EINTR);
    return sent == static_cast<ssize_t>(size);
}

bool ChannelThread::stopAsked(int ms) {
    struct pollfd wake = {wake_[0], POLLIN, 0};
    return poll(&wake, 1, ms) > 0;
}

void *ChannelThread::main(void *self) {
    ChannelThread *thread = static_cast<ChannelThread *>(self);
    thread->loop();
    thread->ended();
    return NULL;
}

void ChannelThread::loop() {
    uint8_t data[2048];
    for (;;) {
        struct pollfd fds[2 + kWatchMax];
        fds[0].fd = wake_[0];
        fds[0].events = POLLIN;
        fds[1].fd = fd_;
        fds[1].events = POLLIN;
        const unsigned own = watch(fds + 2, kWatchMax);
        for (unsigned i = 0; i < 2 + own; ++i) {
            fds[i].revents = 0;
        }
        const int n = poll(fds, 2 + own, -1);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 || fds[0].revents) {
            return;
        }
        if (own) {
            ready(fds + 2, own);
        }
        if (fds[1].revents & POLLIN) {
            const ssize_t got = recv(fd_, data, sizeof(data), MSG_DONTWAIT);
            if (got > 0) {
                datagram(data, static_cast<size_t>(got));
            } else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
                return; // the application's end is closed
            }
        } else if (fds[1].revents & (POLLHUP | POLLERR | POLLNVAL)) {
            return;
        }
    }
}

} // namespace process
} // namespace nbt
