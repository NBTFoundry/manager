// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TESTS_TOUCH_CAMERA_HPP
#define NBT_TESTS_TOUCH_CAMERA_HPP
/* The touch port shared with iDrive and the camera of BMW Gesture Control
 * (nbt/gui/touch_input.hpp, TouchSocket), on the machine's own network stack:
 * tests/test_touch.cpp on the desktop, tests/vm_manager_probe.cpp on QNX. */
#include "nbt/core/unique_fd.hpp"
#include "nbt/gui/touch_input.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

namespace touch_camera {

class Unit {
public:
    Unit()
        : idrive_(socket(AF_INET, SOCK_DGRAM, 0)), screen_(socket(AF_INET, SOCK_DGRAM, 0)),
          camera_(socket(AF_INET, SOCK_DGRAM, 0)), port_(0), screenPort_(0) {
        const int on = 1;
        (void)setsockopt(idrive_.get(), SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
#ifdef __QNXNTO__ // Linux spreads datagrams over sockets that both have it
        (void)setsockopt(idrive_.get(), SOL_SOCKET, SO_REUSEPORT, &on, sizeof(on));
#endif
        port_ = bound(idrive_.get(), INADDR_ANY);
        screenPort_ = bound(screen_.get(), INADDR_LOOPBACK);
        (void)bound(camera_.get(), INADDR_LOOPBACK);
    }
    uint16_t port() const {
        return port_;
    }
    uint16_t screenPort() const {
        return screenPort_;
    }
    /* A finger or a gesture; who gets it: 'm' the manager, 'i' iDrive, '-' nobody, '2' both. */
    char finger(nbt::gui::TouchSocket &manager) {
        const uint8_t ident[4] = {0xB0, 0x04, 0x80, 0x02};
        return send(screen_.get(), ident, manager);
    }
    char gesture(nbt::gui::TouchSocket &manager) {
        const uint8_t ident[4] = {0xB5, 0x30, 0x80, 0x05};
        return send(camera_.get(), ident, manager);
    }

private:
    static uint16_t bound(int fd, uint32_t address) {
        struct sockaddr_in at;
        socklen_t size = sizeof(at);
        memset(&at, 0, sizeof(at));
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(address);
        if (bind(fd, reinterpret_cast<struct sockaddr *>(&at), sizeof(at)) ||
            getsockname(fd, reinterpret_cast<struct sockaddr *>(&at), &size)) {
            return 0;
        }
        return ntohs(at.sin_port);
    }
    char send(int from, const uint8_t *ident, nbt::gui::TouchSocket &manager) {
        uint8_t bytes[24] = {0};
        struct sockaddr_in to;
        memset(&to, 0, sizeof(to));
        to.sin_family = AF_INET;
        to.sin_port = htons(port_);
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        memcpy(bytes, ident, 4);
        bytes[7] = 16;
        if (sendto(from, bytes, sizeof(bytes), 0, reinterpret_cast<struct sockaddr *>(&to),
                   sizeof(to)) != static_cast<ssize_t>(sizeof(bytes))) {
            return '!';
        }
        bool mine = false, theirs = false;
        for (unsigned i = 0; i < 20 && !mine && !theirs; ++i) {
            uint8_t got[64];
            mine = manager.receive(got, sizeof(got)) > 0;
            theirs = recv(idrive_.get(), got, sizeof(got), MSG_DONTWAIT) > 0;
            if (!mine && !theirs) {
                usleep(5000);
            }
        }
        return mine && theirs ? '2' : mine ? 'm' : theirs ? 'i' : '-';
    }

    nbt::core::UniqueFd idrive_, screen_, camera_;
    uint16_t port_, screenPort_;
};

#define CAMERA_CHECK(cond)                                                                         \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            return #cond;                                                                          \
        }                                                                                          \
    } while (0)

/* NULL when all is well. */
inline const char *fault() {
    Unit unit;
    CAMERA_CHECK(unit.port() && unit.screenPort());
    nbt::gui::TouchSocket socket;
    socket.setPort(unit.port());
    CAMERA_CHECK(unit.finger(socket) == 'i' && unit.gesture(socket) == 'i');
    CAMERA_CHECK(socket.own(true));
    // Whoever sends touches is not known yet: the manager wants them all.
    CAMERA_CHECK(unit.gesture(socket) == 'm' && unit.gesture(socket) == 'm');
    CAMERA_CHECK(unit.finger(socket) == 'm');
    CAMERA_CHECK(unit.gesture(socket) == 'm'); // the last one iDrive misses
    CAMERA_CHECK(unit.gesture(socket) == 'i' && unit.gesture(socket) == 'i');
    CAMERA_CHECK(unit.finger(socket) == 'm' && unit.finger(socket) == 'm');
    CAMERA_CHECK(socket.own(false));
    CAMERA_CHECK(unit.finger(socket) == 'i' && unit.gesture(socket) == 'i');
    CAMERA_CHECK(socket.own(true)); // it remembers the touch controller
    CAMERA_CHECK(unit.finger(socket) == 'm' && unit.gesture(socket) == 'm');
    CAMERA_CHECK(unit.gesture(socket) == 'i' && unit.finger(socket) == 'm');
    return NULL;
}

} // namespace touch_camera

#endif
