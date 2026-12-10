// SPDX-License-Identifier: MPL-2.0
#include "nbt/app_settings.h"
#include "nbt/core/system.hpp"
#include "nbt/usb/ownership.hpp"
#include "nbt/worker/phone_channel.hpp"
#include "nbt/worker/phone_link.hpp"
#include "nbt/worker/web.hpp"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
using namespace nbt;
int main(int argc, char **argv) {
    usb::Ownership owner;
    if (argc == 2 && !strcmp(argv[1], "--owner")) {
        return owner.acquire() ? 0 : 1;
    }
    if (argc != 5) {
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    storage::ManagedRoot root;
    if (!root.initialize(argv[1]).ok()) {
        return 3;
    }
    process::RealChildRunner children;
    process::RealHostControl hosts;
    worker::Worker work(root, children, hosts);
    worker::WebServer web(work);
    worker::PhoneChannel channel;
    const bool door = getenv("NBT_TEST_USB_DOOR") != NULL; // as the door serves a cable
    if (!web.initialize(door).ok()) {
        return 4;
    }
    channel.offerOnly(door);
    const int control = atoi(argv[2]), raw = atoi(argv[3]), replacement = atoi(argv[4]);
    const char target[] = "usb:0123456789abcdef0123456789abcdef:worker";
    channel.attach(core::UniqueFd(raw), target, 1);
    char input[1024] = {};
    size_t used = 0;
    for (;;) {
        core::Result<uint64_t> now = core::monotonicMs();
        if (!now.ok()) {
            return 5;
        }
        fd_set readers, writers;
        FD_ZERO(&readers);
        FD_ZERO(&writers);
        FD_SET(control, &readers);
        int highest = control;
        web.sets(&readers, &writers, &highest);
        channel.sets(&readers, &writers, &highest);
        struct timeval timeout = {0, 10000};
        if (select(highest + 1, &readers, &writers, NULL, &timeout) < 0 && errno != EINTR) {
            return 6;
        }
        if (FD_ISSET(control, &readers)) {
            const ssize_t n = recv(control, input + used, sizeof(input) - 1 - used, 0);
            if (n <= 0) {
                break;
            }
            used += static_cast<size_t>(n);
            input[used] = 0;
            char *end = strchr(input, '\n');
            if (end) {
                *end = 0;
                if (!strcmp(input, "QUIT")) {
                    break;
                }
                char reply[2048] = {};
                if (!strcmp(input, "RECONNECT")) {
                    channel.attach(core::UniqueFd(replacement), target, now.value());
                    strcpy(reply, "OK\n");
                } else if (!strcmp(input, "WIFI COUNT")) {
                    snprintf(reply, sizeof(reply), "%d\n", storage::PhoneStore(root).wifiCount());
                } else if (!strncmp(input, "FORGET ", 7)) {
                    strcpy(reply, storage::PhoneStore(root).remove(input + 7) ? "OK\n" : "ERR\n");
                } else if (!strncmp(input, "WIFI REMEMBER ", 14)) {
                    strcpy(reply,
                           storage::PhoneStore(root).rememberWifi(input + 14) ? "OK\n" : "ERR\n");
                } else if (!strcmp(input, "WIFI ENV")) {
                    nbt_bridge_requirement bridge = {};
                    bridge.major = 1;
                    bridge.minor = 21;
                    strcpy(bridge.optional, "wifi");
                    nbt_app_environment env;
                    if (nbt_app_environment_build(root.legacy(), "test", "user", &bridge, NULL,
                                                  &env)) {
                        strcpy(reply, "ERR\n");
                    } else {
                        strcpy(reply, "NONE\n");
                        for (unsigned i = 0; env.list[i]; ++i) {
                            if (!strncmp(env.list[i], "NBT_WIFI_PHONE_COUNT=", 21)) {
                                snprintf(reply, sizeof(reply), "%s\n", env.list[i]);
                            }
                        }
                    }
                } else if (!strcmp(input, "LINK")) {
                    snprintf(
                        reply, sizeof(reply), "%s\n",
                        worker::phoneLink(channel.ready(), web.api().wifiHeardMs(), now.value()));
                } else if (!strcmp(input, "OWNER")) {
                    strcpy(reply, owner.acquire() ? "OK\n" : "BUSY\n");
                } else if (!strcmp(input, "WANTED")) {
                    strcpy(reply, usb::Ownership::takeWanted() ? "YES\n" : "NO\n");
                } else if (!strcmp(input, "RELEASE")) {
                    owner.release();
                    strcpy(reply, "OK\n");
                } else if (!web.api().local(input, now.value(),
                                            core::Span<char>(reply, sizeof(reply)))) {
                    strcpy(reply, "ERR phones\n");
                }
                if (send(control, reply, strlen(reply), 0) != static_cast<ssize_t>(strlen(reply))) {
                    return 7;
                }
                used = 0;
            } else if (used == sizeof(input) - 1) {
                return 8;
            }
        }
        const bool active = channel.active();
        channel.poll(web, now.value());
        web.handle(work, &readers, &writers, now.value());
        if (active && !channel.active()) {
            web.usbDetached(now.value());
        }
    }
    web.close(work);
    return 0;
}
