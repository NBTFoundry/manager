// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/accessory_service.hpp"
#include "nbt/usb/ownership.hpp"
#include "nbt/util.h"
#include "nbt/worker/phone_usb.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static uint64_t now() {
    uint64_t value = 0;
    (void)nbt_monotonic_ms(&value);
    return value;
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "accessory")) {
        int sockets[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets)) {
            return 7;
        }
        nbt::core::UniqueFd peer(sockets[1]);
        nbt::process::AccessoryService service;
        if (!service.start("test", sockets[0], true)) {
            close(sockets[0]);
            return 8;
        }
        service.stop();
        return 0;
    }
#ifdef __QNX__
    int descriptors[2];
    if (pipe(descriptors)) {
        return 11;
    }
    const int first = fcntl(descriptors[0], F_SETFD, FD_CLOEXEC);
    const int repeated = fcntl(descriptors[0], F_SETFD, FD_CLOEXEC);
    close(descriptors[0]);
    close(descriptors[1]);
    printf("QNX close-on-exec setup: first=%d repeated=%d\n", first, repeated);
    if (first < 0 || repeated < 0) {
        return 12;
    }
#endif
    const uint64_t began = now();
    uint64_t stopped = 0;
    nbt::usb::Ownership accessory;
    const bool returning = argc == 2 && !strcmp(argv[1], "returning");
    const bool occupied = returning || (argc == 2 && !strcmp(argv[1], "occupied"));
    if (occupied && !accessory.acquire()) {
        return 13;
    }
    if (returning) {
        accessory.markAccessoryApp();
    }
    {
        nbt::worker::PhoneUsb usb;
        const bool started = usb.start("0123456789abcdef0123456789abcdef");
        if (!started || now() - began > 200) {
            printf("FAIL Manager start: started=%d elapsed=%llu ms errno=%d\n", started ? 1 : 0,
                   static_cast<unsigned long long>(now() - began), errno);
            return 1;
        }
        const char *log = getenv("NBT_FAKE_USBDI_LOG");
        if (occupied) {
            usleep(200000);
            if (usb.takeStream().valid() || (log && !access(log, F_OK))) {
                puts("FAIL Manager touched an accessory application's USB session");
                return 14;
            }
            accessory.release();
        }
        for (unsigned i = 0; log && access(log, F_OK) && i < 300; ++i) {
            usleep(10000);
        }
        if (log && access(log, F_OK)) {
            puts("FAIL background worker never started");
            return 2;
        }
        if (argc == 2 && !strcmp(argv[1], "retry")) {
            usleep(5800000);
        }
        nbt::core::UniqueFd stream;
        if ((argc == 2 && !strcmp(argv[1], "stream")) || occupied) {
            for (unsigned attempt = 0; attempt < 650 && !stream.valid(); ++attempt) {
                stream = usb.takeStream();
                if (!stream.valid()) {
                    usleep(10000);
                }
            }
            if (!stream.valid()) {
                puts("FAIL successful USB socket configuration discarded the stream");
                return 10;
            }
        }
        stopped = now();
        usb.stop();
        if (now() - stopped > 100) {
            puts("FAIL Manager stop waited for USB");
            return 3;
        }
    }
    if (now() - stopped > 100) {
        puts("FAIL Manager destruction waited for USB");
        return 6;
    }
    if (argc == 2 && !strcmp(argv[1], "handoff")) {
        const pid_t child = fork();
        if (!child) {
            execl(argv[0], argv[0], "accessory", static_cast<char *>(NULL));
            _exit(127);
        }
        int status = 0;
        if (child <= 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
            WEXITSTATUS(status)) {
            puts("FAIL application host could not acquire USB after asynchronous release");
            return 9;
        }
    }
    // The front end has gone while physical cleanup can still be in progress.
    // Its worker must retain its state, release USB and finish safely.
    nbt::usb::Ownership owner;
    bool acquired = false;
    for (unsigned i = 0; i < 200 && !acquired; ++i) {
        acquired = owner.acquire();
        if (!acquired) {
            usleep(10000);
        }
    }
    if (!acquired) {
        puts("FAIL background USB cleanup retained ownership");
        return 4;
    }
    puts("Manager USB lifecycle: PASS");
    return 0;
}
