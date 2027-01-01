// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/someip_service.hpp"
#include "someip_link.hpp"

#include "nbt/log.h"
#include "nbt/util.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

namespace nbt {
namespace process {

using namespace someip;

SomeipService::SomeipService()
    : app_(), policy_(), fd_(-1), wake_(), thread_(), running_(false), appGone_(false),
      links_(NULL), notes_(0), turn_(NULL) {
    wake_[0] = wake_[1] = -1;
}

SomeipService::~SomeipService() {
    stop();
}

bool SomeipService::start(const char *app, const nbt_someip_policy &policy, int fd,
                          ClusterTurn *turn) {
    stop();
    if (!app || strlen(app) >= sizeof(app_) || fd < 0) {
        return false;
    }
    links_ = static_cast<Link *>(calloc(NBT_SOMEIP_LINKS, sizeof(Link)));
    if (!links_ || pipe(wake_)) {
        free(links_);
        links_ = NULL;
        return false;
    }
    for (unsigned i = 0; i < NBT_SOMEIP_LINKS; ++i) {
        links_[i].fd = -1;
    }
    memcpy(app_, app, strlen(app) + 1);
    policy_ = policy;
    turn_ = turn;
    fd_ = fd;
    appGone_ = false;
    notes_ = 0;
    (void)fcntl(fd_, F_SETFD, FD_CLOEXEC);
    (void)fcntl(fd_, F_SETFL, fcntl(fd_, F_GETFL) | O_NONBLOCK);
    (void)fcntl(wake_[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(wake_[1], F_SETFD, FD_CLOEXEC);
    // The host's signals stay with its loop.
    sigset_t all, previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    running_ = pthread_create(&thread_, NULL, &SomeipService::main, this) == 0;
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    if (!running_) {
        close(wake_[0]);
        close(wake_[1]);
        wake_[0] = wake_[1] = -1;
        fd_ = -1;
        free(links_);
        links_ = NULL;
    }
    return running_;
}

void SomeipService::stop() {
    if (running_) {
        const char byte = 0;
        if (write(wake_[1], &byte, 1) != 1) {
            nbt_logf("host %s: someip: cannot wake its thread (errno %d)", app_, errno);
        }
        pthread_join(thread_, NULL);
        running_ = false;
    }
    int *const fds[] = {&fd_, &wake_[0], &wake_[1]};
    for (unsigned i = 0; i < 3; ++i) {
        if (*fds[i] >= 0) {
            close(*fds[i]);
            *fds[i] = -1;
        }
    }
    for (unsigned i = 0; links_ && i < NBT_SOMEIP_LINKS; ++i) {
        if (links_[i].fd >= 0) {
            close(links_[i].fd);
        }
    }
    free(links_);
    links_ = NULL;
}

void *SomeipService::main(void *self) {
    static_cast<SomeipService *>(self)->loop();
    return NULL;
}

void SomeipService::loop() {
    uint8_t *data = static_cast<uint8_t *>(malloc(NBT_SOMEIP_WIRE_MAX + 1));
    if (!data) {
        nbt_logf("host %s: someip: no memory", app_);
        return;
    }
    size_t held = 0; // a datagram in `data` that waits for the cluster; the next ones after it
    for (;;) {
        struct pollfd ready[2 + NBT_SOMEIP_LINKS];
        unsigned owner[2 + NBT_SOMEIP_LINKS];
        bool waiting = false; // a whole message for the application
        nfds_t count = 0;
        for (unsigned i = 0; i < NBT_SOMEIP_LINKS; ++i) {
            const Link &l = links_[i];
            waiting = waiting || (l.fd >= 0 && l.inWant && l.inSize == l.inWant);
        }
        ready[count].fd = wake_[0];
        ready[count].events = POLLIN;
        ready[count++].revents = 0;
        ready[count].fd = appGone_ || (held && !waiting) ? -1 : fd_;
        ready[count].events = static_cast<short>((held ? 0 : POLLIN) | (waiting ? POLLOUT : 0));
        ready[count++].revents = 0;
        for (unsigned i = 0; i < NBT_SOMEIP_LINKS; ++i) {
            const Link &l = links_[i];
            if (l.fd < 0) {
                continue;
            }
            const bool full = l.inWant && l.inSize == l.inWant;
            ready[count].fd = l.fd;
            ready[count].events = static_cast<short>(
                !l.connected ? POLLOUT : ((full ? 0 : POLLIN) | (l.outSize ? POLLOUT : 0)));
            ready[count].revents = 0;
            owner[count++] = i;
        }
        const int n = poll(ready, count, held ? 20 : 100);
        const uint64_t now = nowMs();
        if (n < 0 && errno != EINTR) {
            break;
        }
        if (ready[0].revents & POLLIN) {
            break; // stop(): the application has ended
        }
        if (held && may(data, held, now)) {
            handle(data, held, now);
            held = 0;
        }
        if (!held && (ready[1].revents & (POLLIN | POLLERR | POLLHUP))) {
            for (unsigned i = 0; i < 64; ++i) { // then the links get their turn
                const ssize_t size = recv(fd_, data, NBT_SOMEIP_WIRE_MAX + 1, 0);
                if (size > 0 && !may(data, static_cast<size_t>(size), now)) {
                    held = static_cast<size_t>(size);
                    break;
                }
                if (size > 0) {
                    handle(data, static_cast<size_t>(size), now);
                    continue;
                }
                if (size == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                    appGone_ = true; // its links are delivered and closed by stop()
                }
                break;
            }
        }
        for (nfds_t k = 2; k < count; ++k) {
            const unsigned i = owner[k];
            Link &l = links_[i];
            if (l.fd != ready[k].fd) {
                continue; // ended while handling the application's datagrams
            }
            if (!l.connected) {
                if (ready[k].revents) {
                    connected(i);
                } else if (now >= l.deadlineMs) {
                    note("host %s: someip link %u to %s: no connection in %llu ms", app_, i,
                         nbt_someip_unit_name(l.unit), static_cast<unsigned long long>(kConnectMs));
                    end(i, NBT_SOMEIP_OPENED, NBT_SOMEIP_UNREACHABLE, ETIMEDOUT);
                }
                continue;
            }
            if ((ready[k].revents & POLLOUT) && !flush(i)) {
                continue;
            }
            if (ready[k].revents & (POLLIN | POLLERR | POLLHUP)) {
                receive(i);
            }
        }
        for (unsigned i = 0; !appGone_ && i < NBT_SOMEIP_LINKS; ++i) {
            const Link &l = links_[i];
            if (l.fd >= 0 && l.inWant && l.inSize == l.inWant && !deliver(i)) {
                break; // the application's queue is full
            }
        }
    }
    if (held) {
        handle(data, held, nowMs()); // its last words come with the rest
    }
    finish();
    free(data);
}

void SomeipService::note(const char *format, ...) {
    char line[NBT_LOG_LINE];
    if (notes_ > kNotesMax) {
        return;
    }
    if (notes_++ == kNotesMax) {
        nbt_logf("host %s: someip: further link events not logged", app_);
        return;
    }
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    nbt_logf("%s", line);
}

void SomeipService::finish() {
    uint8_t *data = static_cast<uint8_t *>(malloc(NBT_SOMEIP_WIRE_MAX + 1));
    const uint64_t start = nowMs();
    appGone_ = true; // nothing more goes to the application
    for (unsigned i = 0; data && i < 256; ++i) {
        const ssize_t size = recv(fd_, data, NBT_SOMEIP_WIRE_MAX + 1, MSG_DONTWAIT);
        if (size <= 0) {
            break;
        }
        handle(data, static_cast<size_t>(size), start);
    }
    free(data);
    // Links with nothing left to send end now; the others get their turn.
    for (unsigned i = 0; i < NBT_SOMEIP_LINKS; ++i) {
        if (links_[i].fd >= 0 && !links_[i].outSize) {
            end(i, 0, NBT_SOMEIP_OK, 0);
        }
    }
    for (uint64_t now = start; now - start < kFinishMs; now = nowMs()) {
        struct pollfd ready[NBT_SOMEIP_LINKS];
        unsigned owner[NBT_SOMEIP_LINKS];
        nfds_t count = 0;
        for (unsigned i = 0; i < NBT_SOMEIP_LINKS; ++i) {
            if (links_[i].fd >= 0) {
                ready[count].fd = links_[i].fd;
                ready[count].events = POLLOUT;
                ready[count].revents = 0;
                owner[count++] = i;
            }
        }
        if (!count) {
            break;
        }
        const uint64_t left = kFinishMs - (now - start);
        if (poll(ready, count, static_cast<int>(left < 50 ? left : 50)) < 0 && errno != EINTR) {
            break;
        }
        for (nfds_t k = 0; k < count; ++k) {
            const unsigned i = owner[k];
            Link &l = links_[i];
            if (!ready[k].revents) {
                continue;
            }
            if (!l.connected) {
                int error = 0;
                socklen_t size = sizeof(error);
                if (getsockopt(l.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0 || error) {
                    end(i, 0, NBT_SOMEIP_OK, 0);
                    continue;
                }
                l.connected = true;
            }
            if (flush(i) && !l.outSize) {
                note("host %s: someip link %u: delivered after the application ended", app_, i);
                end(i, 0, NBT_SOMEIP_OK, 0);
            }
        }
    }
    for (unsigned i = 0; i < NBT_SOMEIP_LINKS; ++i) {
        if (links_[i].fd >= 0) {
            note("host %s: someip link %u: %u bytes not delivered", app_, i,
                 static_cast<unsigned>(links_[i].outSize));
            end(i, 0, NBT_SOMEIP_OK, 0);
        }
    }
}

} // namespace process
} // namespace nbt