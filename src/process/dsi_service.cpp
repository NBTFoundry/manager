// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/dsi_service.hpp"
#include "dsi_clients.hpp"

#include "nbt/log.h"
#include "nbt/most/dsi_client.hpp"
#include "nbt/process/wireless_log.hpp"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

namespace nbt {
namespace process {

namespace {

const unsigned kStartTries = 3;
const unsigned kNotesMax = 40;

} // namespace

DsiService::DsiService()
    : app_(), library_(), policy_(), fd_(-1), wake_(), thread_(), running_(false), stopping_(false),
      bound_(), btGap_(), btRegisterMs_(0), btConnectMs_(0), btConnectNode_(0), notes_(0),
      dropped_(0) {
    wake_[0] = wake_[1] = -1;
    btGap_.clear();
}

DsiService::~DsiService() {
    stop();
}

bool DsiService::start(const char *app, const nbt_dsi_policy &policy, int fd, const char *library) {
    stop();
    if (!app || strlen(app) >= sizeof(app_) || fd < 0 ||
        (library && strlen(library) >= sizeof(library_)) || pipe(wake_)) {
        return false;
    }
    memcpy(app_, app, strlen(app) + 1);
    library_[0] = 0;
    if (library) {
        memcpy(library_, library, strlen(library) + 1);
    }
    policy_ = policy;
    fd_ = fd;
    notes_ = dropped_ = 0;
    stopping_ = false;
    memset(bound_, 0, sizeof(bound_));
    btGap_.clear();
    (void)fcntl(fd_, F_SETFD, FD_CLOEXEC);
    (void)fcntl(fd_, F_SETFL, fcntl(fd_, F_GETFL) | O_NONBLOCK);
    (void)fcntl(wake_[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(wake_[0], F_SETFL, fcntl(wake_[0], F_GETFL) | O_NONBLOCK);
    (void)fcntl(wake_[1], F_SETFD, FD_CLOEXEC);
    (void)fcntl(wake_[1], F_SETFL, fcntl(wake_[1], F_GETFL) | O_NONBLOCK);
    // The host's signals stay with its loop.
    sigset_t all, previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    running_ = pthread_create(&thread_, NULL, &DsiService::main, this) == 0;
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    if (!running_) {
        ::close(wake_[0]);
        ::close(wake_[1]);
        wake_[0] = wake_[1] = -1;
        fd_ = -1;
    }
    return running_;
}

void DsiService::stop() {
    if (running_) {
        {
            core::LockGuard lock(dsi::servicesLock);
            stopping_ = true;
        }
        const char byte = 'Q';
        const ssize_t sent = write(wake_[1], &byte, 1);
        if (sent != 1 && errno != EAGAIN && errno != EWOULDBLOCK) {
            nbt_logf("host %s: dsi: cannot wake its thread (errno %d)", app_, errno);
        }
        pthread_join(thread_, NULL);
        running_ = false;
    }
    for (unsigned i = 0; i < NBT_DSI_CLIENTS; ++i) {
        close(i);
    }
    if (dropped_) {
        nbt_logf("host %s: dsi: %u messages not delivered (its queue full)", app_, dropped_);
    }
    core::LockGuard lock(dsi::servicesLock); // no connection thread writes to fd_ now
    btGap_.clear();
    stopping_ = false;
    int *const fds[] = {&fd_, &wake_[0], &wake_[1]};
    for (unsigned i = 0; i < 3; ++i) {
        if (*fds[i] >= 0) {
            ::close(*fds[i]);
            *fds[i] = -1;
        }
    }
}

void *DsiService::main(void *self) {
    static_cast<DsiService *>(self)->loop();
    return NULL;
}

void DsiService::loop() {
    uint8_t *data = static_cast<uint8_t *>(malloc(NBT_DSI_WIRE_MAX + 1));
    bool gone = false;
    if (!data) {
        nbt_logf("host %s: dsi: no memory", app_);
        return;
    }
    while (!gone) {
        struct pollfd ready[2] = {{wake_[0], POLLIN, 0}, {fd_, POLLIN, 0}};
        if (poll(ready, 2, -1) < 0 && errno != EINTR) {
            break;
        }
        if ((ready[0].revents & POLLIN) && handleWake()) {
            break; // stop(): the application has ended
        }
        for (unsigned i = 0; (ready[1].revents & (POLLIN | POLLERR | POLLHUP)) && i < 64; ++i) {
            const ssize_t size = recv(fd_, data, NBT_DSI_WIRE_MAX + 1, 0);
            if (size > 0) {
                handle(data, static_cast<size_t>(size));
                continue;
            }
            gone = size == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR);
            break;
        }
    }
    // What the application sent before it ended still goes out.
    for (unsigned i = 0; i < 256; ++i) {
        const ssize_t size = recv(fd_, data, NBT_DSI_WIRE_MAX + 1, MSG_DONTWAIT);
        if (size <= 0) {
            break;
        }
        handle(data, static_cast<size_t>(size));
    }
    free(data);
}

void DsiService::handle(const uint8_t *data, size_t size) {
    nbt_dsi_datagram d;
    if (nbt_dsi_wire_decode(data, size, &d)) {
        const unsigned client = size > 2 && data[2] < NBT_DSI_CLIENTS ? data[2] : 0;
        note("host %s: dsi: malformed datagram (%u bytes)", app_, static_cast<unsigned>(size));
        (void)tell(NBT_DSI_REFUSED, client, NBT_DSI_MALFORMED);
        return;
    }
    switch (d.kind) {
    case NBT_DSI_OPEN:
        open(d.client, d.body, d.size);
        break;
    case NBT_DSI_REQUEST:
    case NBT_DSI_NOTIFY:
        send(d);
        break;
    case NBT_DSI_CLOSE:
        close(d.client);
        break;
    default:
        (void)tell(NBT_DSI_REFUSED, d.client, NBT_DSI_MALFORMED);
        break;
    }
}

void DsiService::open(unsigned client, const uint8_t *name, size_t size) {
    const nbt_dsi_rule *rule =
        nbt_dsi_policy_find(&policy_, reinterpret_cast<const char *>(name), size);
    if (bound_[client]) {
        (void)tell(NBT_DSI_OPENED, client, NBT_DSI_BUSY);
        return;
    }
    if (!rule) {
        note("host %s: dsi: %.*s is not in its policy", app_, static_cast<int>(size), name);
        (void)tell(NBT_DSI_OPENED, client, NBT_DSI_UNDECLARED);
        return;
    }
    Service *s;
    bool start = false;
    {
        core::LockGuard lock(dsi::servicesLock);
        s = dsi::serviceNamed(rule->name);
        if (s && s->owner) {
            (void)tell(NBT_DSI_OPENED, client, NBT_DSI_BUSY);
            return;
        }
        start = s && !s->client && s->tries < kStartTries;
    }
    if (start) {
        startClient(s, *rule);
    }
    core::LockGuard lock(dsi::servicesLock);
    if (!s || !s->client) {
        (void)tell(NBT_DSI_OPENED, client, NBT_DSI_UNAVAILABLE);
        return;
    }
    s->owner = this;
    s->slot = client;
    bound_[client] = s;
    if (s->translateGap23) {
        btGap_.clear();
    }
    (void)tell(NBT_DSI_OPENED, client, NBT_DSI_OK);
    if (s->attached && s->translateGap23) {
        wirelessLog("bt gap attached 23.1");
    }
    if (s->attached) {
        (void)tell(NBT_DSI_ATTACHED, client, 0);
    }
}

void DsiService::send(const nbt_dsi_datagram &d) {
    Service *s = bound_[d.client];
    const bool request = d.kind == NBT_DSI_REQUEST;
    if (!s) {
        (void)tell(NBT_DSI_REFUSED, d.client, NBT_DSI_NOT_OPEN, d.id);
        return;
    }
    const nbt_dsi_rule *rule = nbt_dsi_policy_find(&policy_, s->name, strlen(s->name));
    if (request ? !nbt_dsi_rule_allows_request(rule, d.id)
                : !nbt_dsi_rule_allows_notification(rule, d.id)) {
        note("host %s: dsi: %s %s 0x%x refused (not in its policy)", app_, s->name,
             request ? "request" : "notification", static_cast<unsigned>(d.id));
        (void)tell(NBT_DSI_REFUSED, d.client, request ? NBT_DSI_NO_REQUEST : NBT_DSI_NO_NOTIFY,
                   d.id);
        return;
    }
    bool needReqSub = false;
    const uint32_t wireId = prepareBtGapSend(s, request, d, &needReqSub);
    if (needReqSub) {
        (void)s->client->notify(kBtGapInfServiceRequest);
    }
    const int sent = request ? s->client->request(wireId, d.body, d.size) : s->client->notify(d.id);
    if (sent) {
        (void)tell(NBT_DSI_REFUSED, d.client, NBT_DSI_UNAVAILABLE, d.id);
    }
}

void DsiService::close(unsigned client) {
    core::LockGuard lock(dsi::servicesLock);
    Service *s = client < NBT_DSI_CLIENTS ? bound_[client] : NULL;
    if (s && s->owner == this) {
        s->owner = NULL;
    }
    if (s && s->translateGap23) {
        btGap_.clear();
        wirelessLog("bt gap closed");
    }
    if (client < NBT_DSI_CLIENTS) {
        bound_[client] = NULL;
    }
}

void DsiService::attached(unsigned client, bool now) {
    const Service *s = client < NBT_DSI_CLIENTS ? bound_[client] : NULL;
    if (s && s->translateGap23) {
        wirelessLog("bt gap %s 23.1", now ? "attached" : "detached");
    }
    (void)tell(now ? NBT_DSI_ATTACHED : NBT_DSI_DETACHED, client, 0);
}

void DsiService::message(unsigned client, uint32_t type, uint32_t id, uint32_t sequence,
                         const uint8_t *body, uint32_t size) {
    Service *s = client < NBT_DSI_CLIENTS ? bound_[client] : NULL;
    uint8_t mappedErr[4];
    size_t zeroPad = 0;
    if (!filterBtGapMessage(client, s, &id, &body, size, mappedErr, &zeroPad)) {
        return;
    }
    if (size > NBT_DSI_WIRE_BODY_MAX || size + zeroPad > NBT_DSI_WIRE_BODY_MAX) {
        ++dropped_;
        return;
    }
    if (!tell(NBT_DSI_DATA, client, 0, id, type, sequence, body, size, zeroPad)) {
        ++dropped_;
    }
}

bool DsiService::tell(uint8_t kind, unsigned client, uint8_t argument, uint32_t id, uint32_t type,
                      uint32_t sequence, const uint8_t *body, size_t size, size_t zeroPad) {
    uint8_t out[NBT_DSI_WIRE_MAX];
    const int n = nbt_dsi_wire_encode(kind, static_cast<uint8_t>(client), argument, id, type,
                                      sequence, body, size, out, sizeof(out));
    if (n <= 0 || fd_ < 0 || static_cast<size_t>(n) + zeroPad > sizeof(out)) {
        return false;
    }
    if (zeroPad) {
        memset(out + n, 0, zeroPad);
    }
    const size_t total = static_cast<size_t>(n) + zeroPad;
    // Never waits: a connection thread must not stall on a full queue.
    return ::send(fd_, out, total, MSG_DONTWAIT) == static_cast<ssize_t>(total);
}

void DsiService::note(const char *format, ...) {
    char line[NBT_LOG_LINE];
    if (notes_ > kNotesMax) {
        return;
    }
    if (notes_++ == kNotesMax) {
        nbt_logf("host %s: dsi: further events not logged", app_);
        return;
    }
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    nbt_logf("%s", line);
}

} // namespace process
} // namespace nbt
