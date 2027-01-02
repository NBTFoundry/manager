// SPDX-License-Identifier: MPL-2.0
#include "nbt/core/system.hpp"
#include "nbt/gui/worker_channel.hpp"
#include "nbt/gui/worker_client.hpp"

#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* Reads one line from `fd` into `line` (without the newline). */
static bool readLine(int fd, char *line, size_t size) {
    size_t used = 0;
    char byte;
    while (used + 1 < size && read(fd, &byte, 1) == 1) {
        if (byte == '\n') {
            line[used] = 0;
            return true;
        }
        line[used++] = byte;
    }
    return false;
}

/* A worker that takes 3.5 s to answer SESSION, as the car's did while it
 * prepared Wi-Fi Direct (dev62): with the request on the channel's thread, the
 * UI loop keeps turning and the heartbeat may go on (the launcher stops a GUI
 * silent for 3 s). */
static int keepAlive(bool failIdleList = false) {
    int ends[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends)) {
        return 1;
    }
    const pid_t worker = fork();
    if (worker < 0) {
        return 1;
    }
    if (worker == 0) {
        char line[128];
        const struct timespec slow = {3, 500000000};
        close(ends[0]);
        if (!readLine(ends[1], line, sizeof(line)) || strcmp(line, "HELLO 1") ||
            write(ends[1], "HELLO\t1\n", 8) != 8) {
            _exit(1);
        }
        // The channel asks for the list when it starts and when idle.
        bool listed = false;
        while (readLine(ends[1], line, sizeof(line)) && !strcmp(line, "LIST")) {
            const char *reply = listed && failIdleList ? "ERR list\n" : "APPS\t0\n";
            if (write(ends[1], reply, strlen(reply)) != static_cast<ssize_t>(strlen(reply))) {
                _exit(1);
            }
            listed = true;
        }
        if (strcmp(line, "SESSION wfd0 8080")) {
            _exit(1);
        }
        nanosleep(&slow, NULL);
        _exit(write(ends[1], "SESSION\tready\n", 14) == 14 ? 0 : 1);
    }
    close(ends[1]);
    int status = 1;
    {
        nbt::gui::WorkerClient client;
        nbt::gui::WorkerChannel channel(client);
        if (!client.attach(ends[0]).ok() || !channel.start().ok()) {
            return 1;
        }
        const struct timespec tick = {0, 100000000};
        for (unsigned i = 0;; ++i) { // ready once the first LIST is answered, as the GUI
            const nbt::core::Result<uint64_t> now = nbt::core::monotonicMs();
            if (now.get() && channel.alive(now.value())) {
                break;
            }
            if (i > 20) {
                fprintf(stderr, "never ready\n");
                return 1;
            }
            nanosleep(&tick, NULL);
        }
        if (failIdleList) {
            // Go past the heartbeat deadline while the idle LIST requests fail.
            for (unsigned i = 0; i < 35; ++i) {
                nanosleep(&tick, NULL);
                const nbt::core::Result<uint64_t> now = nbt::core::monotonicMs();
                if (!now.get() || !channel.alive(now.value())) {
                    fprintf(stderr, "lost a responsive worker after an idle LIST error\n");
                    return 1;
                }
            }
        }
        nbt::gui::Request request;
        snprintf(request.command, sizeof(request.command), "SESSION wfd0 8080");
        request.timeoutMs = 15000;
        if (!channel.submit(request) || channel.submit(request)) { // one at a time
            return 1;
        }
        char reply[64];
        char command[64];
        bool ok = false;
        unsigned turns = 0;
        while (!channel.take(reply, sizeof(reply), &ok, command, sizeof(command))) {
            const nbt::core::Result<uint64_t> now = nbt::core::monotonicMs();
            if (!now.get() || !channel.alive(now.value()) || ++turns > 100) {
                fprintf(stderr, "not alive after %u turns\n", turns);
                return 1;
            }
            nanosleep(&tick, NULL);
        }
        if (!ok || strcmp(reply, "SESSION\tready") || strcmp(command, "SESSION wfd0 8080") ||
            turns < 30) {
            fprintf(stderr, "reply %s after %u turns\n", reply, turns);
            return 1;
        }
        channel.stop();
        status = 0;
    }
    int exited = 0;
    return waitpid(worker, &exited, 0) == worker && WIFEXITED(exited) && !WEXITSTATUS(exited)
               ? status
               : 1;
}

/* A request of the menu's, sent while the channel's own LIST takes 4 s, then takes 4.5 of its own
 * 5 s: both in their time, so the worker counts as alive throughout (a slow disk). */
static int behindPing() {
    int ends[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends)) {
        return 1;
    }
    const pid_t worker = fork();
    if (worker < 0) {
        return 1;
    }
    if (worker == 0) {
        char line[128];
        close(ends[0]);
        for (unsigned lists = 0; readLine(ends[1], line, sizeof(line));) {
            const bool list = !strcmp(line, "LIST");
            lists += list ? 1u : 0u;
            if (list && lists == 2) {
                (void)usleep(4000000);
            } else if (!strcmp(line, "STATUS")) {
                (void)usleep(4500000);
            }
            const char *reply = list                       ? "APPS\t0\n"
                                : !strcmp(line, "HELLO 1") ? "HELLO\t1\n"
                                                           : "OK\n";
            if (write(ends[1], reply, strlen(reply)) != static_cast<ssize_t>(strlen(reply))) {
                break;
            }
        }
        _exit(0);
    }
    close(ends[1]);
    unsigned dead = 0, tenths = 0;
    bool ok = false;
    {
        nbt::gui::WorkerClient client;
        nbt::gui::WorkerChannel channel(client);
        if (!client.attach(ends[0]).ok() || !channel.start().ok()) {
            return 1;
        }
        (void)usleep(1500000); // ready, and its second LIST, a second after the first, under way
        nbt::gui::Request request;
        snprintf(request.command, sizeof(request.command), "STATUS");
        request.timeoutMs = 5000;
        if (!channel.submit(request)) {
            return 1;
        }
        char reply[64];
        for (; tenths < 120 && !channel.take(reply, sizeof(reply), &ok, NULL, 0); ++tenths) {
            const nbt::core::Result<uint64_t> now = nbt::core::monotonicMs();
            dead += now.get() && channel.alive(now.value()) ? 0u : 1u;
            (void)usleep(100000);
        }
        channel.stop();
    }
    (void)waitpid(worker, NULL, 0);
    if (!ok || dead || tenths < 70) {
        fprintf(stderr, "answered %d after %u.%u s, taken for dead %u times\n", ok, tenths / 10,
                tenths % 10, dead);
        return 1;
    }
    return 0;
}

static int stopWhileBusy() {
    int ends[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends)) {
        return 1;
    }
    const pid_t worker = fork();
    if (worker < 0) {
        return 1;
    }
    if (worker == 0) {
        char line[128];
        close(ends[0]);
        if (!readLine(ends[1], line, sizeof(line)) || strcmp(line, "HELLO 1") ||
            write(ends[1], "HELLO\t1\n", 8) != 8) {
            _exit(1);
        }
        while (readLine(ends[1], line, sizeof(line)) && !strcmp(line, "LIST")) {
            if (write(ends[1], "APPS\t0\n", 7) != 7) {
                _exit(1);
            }
        }
        if (strcmp(line, "SESSION wfd0 8080")) {
            _exit(1);
        }
        struct pollfd pfd = {ends[1], POLLIN, 0};
        if (poll(&pfd, 1, 10000) <= 0) {
            _exit(1);
        }
        char eof = 0;
        _exit(read(ends[1], &eof, 1) == 0 ? 0 : 1);
    }
    close(ends[1]);
    int status = 1;
    {
        nbt::gui::WorkerClient client;
        nbt::gui::WorkerChannel channel(client);
        if (!client.attach(ends[0]).ok() || !channel.start().ok()) {
            return 1;
        }
        const struct timespec tick = {0, 100000000};
        for (unsigned i = 0;; ++i) {
            const nbt::core::Result<uint64_t> now = nbt::core::monotonicMs();
            if (now.get() && channel.alive(now.value())) {
                break;
            }
            if (i > 20) {
                fprintf(stderr, "never ready\n");
                return 1;
            }
            nanosleep(&tick, NULL);
        }
        nbt::gui::Request request;
        snprintf(request.command, sizeof(request.command), "SESSION wfd0 8080");
        request.timeoutMs = 15000;
        if (!channel.submit(request)) {
            return 1;
        }
        const struct timespec settle = {0, 150000000};
        nanosleep(&settle, NULL);
        const nbt::core::Result<uint64_t> started = nbt::core::monotonicMs();
        channel.stop();
        const nbt::core::Result<uint64_t> stopped = nbt::core::monotonicMs();
        if (!started.get() || !stopped.get() || stopped.value() - started.value() >= 1000) {
            fprintf(stderr, "stop took too long\n");
            return 1;
        }
        channel.stop();
        status = 0;
    }
    int exited = 0;
    return waitpid(worker, &exited, 0) == worker && WIFEXITED(exited) && !WEXITSTATUS(exited)
               ? status
               : 1;
}

/* The whole unit stands still while a request waits (something more urgent
 * keeps the processor: simulator, NBT EVO, 10 s): neither the GUI nor the
 * worker runs, and the worker answers as soon as it does. The time the GUI
 * did not run is not the worker's silence. `silent`: a worker that runs and
 * says nothing is still given up on time. */
static int standsStill(bool silent) {
    int ends[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends)) {
        return 1;
    }
    const pid_t worker = fork();
    if (worker < 0) {
        return 1;
    }
    if (worker == 0) {
        char line[128];
        close(ends[0]);
        if (!readLine(ends[1], line, sizeof(line)) || strcmp(line, "HELLO 1") ||
            write(ends[1], "HELLO\t1\n", 8) != 8 || !readLine(ends[1], line, sizeof(line)) ||
            strcmp(line, "RUNNING")) {
            _exit(1);
        }
        const struct timespec held = {2, 0};
        if (!silent) {
            kill(getppid(), SIGSTOP);
        }
        nanosleep(&held, NULL);
        if (silent) {
            _exit(0);
        }
        kill(getppid(), SIGCONT);
        _exit(write(ends[1], "RUNNING\t0\n", 10) == 10 ? 0 : 1);
    }
    close(ends[1]);
    nbt::gui::WorkerClient client;
    char reply[64];
    const nbt::core::Result<uint64_t> start = nbt::core::monotonicMs();
    const bool answered =
        client.attach(ends[0]).ok() &&
        client.request("RUNNING", nbt::core::Span<char>(reply, sizeof(reply)), 800).ok();
    const nbt::core::Result<uint64_t> end = nbt::core::monotonicMs();
    const uint64_t took = start.get() && end.get() ? end.value() - start.value() : 0;
    int exited = 0;
    (void)waitpid(worker, &exited, 0);
    if (silent) {
        if (answered || took < 700 || took > 1500) {
            fprintf(stderr, "a silent worker: answered %d after %llu ms\n", answered ? 1 : 0,
                    static_cast<unsigned long long>(took));
            return 1;
        }
        return 0;
    }
    if (!answered || strcmp(reply, "RUNNING\t0")) {
        fprintf(stderr, "given up after %llu ms of which the unit stood still for 2000\n",
                static_cast<unsigned long long>(took));
        return 1;
    }
    return 0;
}

/* The channel names the request that closed it and why, for the crash report:
 * the worker answers the channel's first LIST, then does `act` on `command`
 * ('s'ilent, 'e'nds, 'g'arbled bytes, 'a'nswers). */
static int failure(const char *command, char act, const char *expected) {
    int ends[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends)) {
        return 1;
    }
    const pid_t worker = fork();
    if (worker < 0) {
        return 1;
    }
    if (worker == 0) {
        char line[128];
        close(ends[0]);
        bool listed = false;
        while (readLine(ends[1], line, sizeof(line))) {
            const bool list = !strcmp(line, "LIST");
            const char *reply = !strcmp(line, "HELLO 1") ? "HELLO\t1\n" : "APPS\t0\n";
            if (!strcmp(line, command) && (!list || listed)) {
                if (act == 'e') {
                    _exit(0);
                }
                reply = act == 's' ? "" : act == 'g' ? "OK\001\n" : "OK\n";
            }
            listed = listed || list;
            if (write(ends[1], reply, strlen(reply)) != static_cast<ssize_t>(strlen(reply))) {
                break;
            }
        }
        _exit(0);
    }
    close(ends[1]);
    char got[32] = "";
    {
        nbt::gui::WorkerClient client;
        nbt::gui::WorkerChannel channel(client);
        if (!client.attach(ends[0]).ok() || !channel.start().ok() || channel.failure()) {
            return 1;
        }
        bool ok = true;
        const struct timespec tick = {0, 20000000};
        if (strcmp(command, "LIST")) {
            nbt::gui::Request request;
            snprintf(request.command, sizeof(request.command), "%s", command);
            request.timeoutMs = 600;
            char reply[64], asked[128];
            if (!channel.submit(request)) {
                return 1;
            }
            for (unsigned i = 0; i < 250; ++i) {
                if (channel.take(reply, sizeof(reply), &ok, asked, sizeof(asked))) {
                    break;
                }
                nanosleep(&tick, NULL);
            }
            if (ok && expected) {
                channel.refuse(asked); // answered, but nothing the menu can read
            }
        } else { // the channel's own, once idle for a second
            for (unsigned i = 0; i < 250 && channel.connected(); ++i) {
                nanosleep(&tick, NULL);
            }
        }
        channel.stop(); // the menu stops it before it writes the report's stage
        snprintf(got, sizeof(got), "%s", channel.failure() ? channel.failure() : "-");
    }
    (void)waitpid(worker, NULL, 0);
    if (strcmp(got, expected ? expected : "-")) {
        fprintf(stderr, "%s: noted %s, expected %s\n", command, got, expected ? expected : "-");
        return 1;
    }
    return 0;
}

static int failures() {
    return failure("AUTOSTART some-app 1", 's', "AUTOSTART.timeout") |
           failure("PHONE STATUS", 'e', "PHONE.ended") | failure("LIST", 'e', "LIST.ended") |
           failure("FILES some-app", 'g', "FILES.garbled") |
           failure("REMOVE some-app", 'a', "REMOVE.unread") | failure("STATUS", 'a', NULL);
}

int main(int argc, char **argv) {
    nbt::gui::WorkerClient client;
    char reply[512];
    if (argc == 2 && !strcmp(argv[1], "keepalive")) {
        return keepAlive();
    }
    if (argc == 2 && !strcmp(argv[1], "list-error")) {
        return keepAlive(true);
    }
    if (argc == 2 && !strcmp(argv[1], "failures")) {
        return failures();
    }
    if (argc == 2 && !strcmp(argv[1], "behind")) {
        return behindPing();
    }
    if (argc == 2 && !strcmp(argv[1], "stop")) {
        return stopWhileBusy();
    }
    if (argc == 2 && (!strcmp(argv[1], "stall") || !strcmp(argv[1], "silent"))) {
        return standsStill(argv[1][1] == 'i');
    }
    if (argc != 3) {
        return 2;
    }
    if (!client.spawnTest(argv[1], argv[2]).ok()) {
        perror("spawn");
        return 1;
    }
    if (!client.request("LIST", nbt::core::Span<char>(reply, sizeof(reply)), 5000).ok() ||
        strcmp(reply, "APPS\t1\ttest") ||
        !client.request("SESSION test lo 0", nbt::core::Span<char>(reply, sizeof(reply)), 5000)
             .ok() ||
        strncmp(reply, "SESSION\t", 8) ||
        !client.request("STATUS", nbt::core::Span<char>(reply, sizeof(reply)), 5000).ok() ||
        strncmp(reply, "STATUS\t", 7) ||
        !client.request("CANCEL", nbt::core::Span<char>(reply, sizeof(reply)), 5000).ok() ||
        strcmp(reply, "OK")) {
        perror("request");
        return 1;
    }
    return 0;
}
