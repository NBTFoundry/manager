// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/kombi/bytes.hpp"
#include "nbt/kombi/pip.hpp"
#include "nbt/process/display_pip.hpp"
#include <arpa/inet.h>
#include <assert.h>
#include <initializer_list>
#include <netinet/tcp.h>
#include <new>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
using namespace nbt::kombi;
using nbt::core::UniqueFd;
using nbt::process::Display;
enum Scenario { Normal, DuringSetup, DuringPost, Missed, Late, Changed, Replaced, Interrupted };

uint16_t bindLocal(UniqueFd &fd, int type) {
    fd.reset(socket(AF_INET, type, 0));
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof(a);
    assert(!bind(fd.get(), reinterpret_cast<sockaddr *>(&a), len));
    assert(!getsockname(fd.get(), reinterpret_cast<sockaddr *>(&a), &len));
    assert(type != SOCK_STREAM || !listen(fd.get(), 2));
    return ntohs(a.sin_port);
}
int connection(int fd) {
    pollfd p = {fd, POLLIN, 0};
    assert(poll(&p, 1, 3000) == 1);
    const int peer = accept(fd, nullptr, nullptr);
    assert(peer >= 0);
    const int enabled = 1;
    assert(!setsockopt(peer, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled)));
    timeval timeout = {3, 0};
    assert(!setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)));
    return peer;
}
void offer(int fd, bool cluster) {
    uint8_t data[29] = {};
    put32(data, 0xb0098001);
    put32(data + 4, 21);
    put16(data + 12, 0x0101);
    data[14] = 2;
    put16(data + 24, cluster ? 620 : 277);
    put16(data + 26, cluster ? 313 : 160);
    data[28] = cluster;
    assert(send(fd, data, sizeof(data), MSG_NOSIGNAL) == sizeof(data));
}

// A real B009 subscription and a B006 peer. Send the changed offer before
// answering state 1 so the next ownership check consumes it during setup.
class Peer {
    UniqueFd guide_, sink_, sd_, event_, signal_;
    pthread_t thread_;
    Scenario scenario_ = Normal;
    std::vector<unsigned> steps_;
    static void *serve(void *arg) {
        static_cast<Peer *>(arg)->run();
        return nullptr;
    }
    void run() {
        UniqueFd sink(connection(sink_.get()));
        offer(sink.get(), scenario_ == Changed);
        if (scenario_ == Changed) {
            char byte;
            assert(recv(sink.get(), &byte, 1, 0) == 0);
            return;
        }
        UniqueFd guide(connection(guide_.get()));
        for (;;) {
            uint8_t header[16], body[128];
            const ssize_t n = recv(guide.get(), header, sizeof(header), MSG_WAITALL);
            if (!n) {
                break;
            }
            assert(n == 16 && get16(header) == 0xb006);
            const size_t size = get32(header + 4) - 8u;
            assert(size >= 4 && size <= sizeof(body));
            assert(recv(guide.get(), body, size, MSG_WAITALL) == ssize_t(size));
            assert(get32(body) == 200);
            const unsigned method = get16(header + 2);
            const unsigned step = method == 9 && size == 59 ? 100u + body[30] : method;
            steps_.push_back(step);
            if (scenario_ == DuringSetup && step == 101) {
                offer(sink.get(), true);
            }
            if (step == 107 && scenario_ == Missed) {
                continue;
            }
            if (step == 107 && scenario_ == Late) {
                usleep(750000);
            }
            const bool invalid = scenario_ == Replaced && method == 2;
            const bool resource = method == 2 && !invalid;
            put32(header + 4, resource ? 9 : 8);
            header[14] = invalid ? 0x81 : 0x80;
            header[15] = invalid ? 0x21 : 0;
            uint8_t answer[17] = {};
            memcpy(answer, header, sizeof(header));
            answer[16] = 1;
            const size_t length = resource ? 17u : 16u;
            const ssize_t sent = send(guide.get(), answer, length, MSG_NOSIGNAL);
            if (step == 107 && scenario_ == Late) {
                break;
            }
            assert(sent == ssize_t(length));
            if (step == 102 && scenario_ == DuringPost) {
                char c;
                assert(read(event_.get(), &c, 1) == 1);
                offer(sink.get(), true);
                assert(write(event_.get(), &c, 1) == 1);
            }
        }
    }

public:
    Endpoints local;
    Peer()
        : local{"127.0.0.1", "127.0.0.1", bindLocal(guide_, SOCK_STREAM),
                bindLocal(sink_, SOCK_STREAM), bindLocal(sd_, SOCK_DGRAM)} {
        int fds[2];
        assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, fds));
        event_.reset(fds[0]);
        signal_.reset(fds[1]);
    }
    void start(Scenario scenario) {
        scenario_ = scenario;
        steps_.clear();
        assert(!pthread_create(&thread_, nullptr, serve, this));
    }
    void switchSink() {
        char c = 1;
        assert(write(signal_.get(), &c, 1) == 1 && read(signal_.get(), &c, 1) == 1);
    }
    void expect(std::initializer_list<unsigned> steps) {
        assert(!pthread_join(thread_, nullptr));
        assert(steps_ == std::vector<unsigned>(steps));
    }
};

struct Fixture final : Guard, Surface {
    Vehicle state = Vehicle::Parked;
    unsigned blanks = 0;
    Vehicle read() override {
        return state;
    }
    bool create() override {
        return true;
    }
    bool destroy() override {
        return true;
    }
    bool show(uint8_t, const uint8_t *pixels, size_t) override {
        if (!pixels) {
            ++blanks;
        }
        return true;
    }
};
struct Instruments final : Display {
    unsigned rpm = 0;
    unsigned capabilities() const override {
        return NBT_HUD_INSTRUMENTS;
    }
    bool tick(const nbt_hud_packet &p, uint64_t, const uint8_t *) override {
        rpm = nbt_hud_number(p.frame);
        return true;
    }
};

void selectionChanged(const char *dir) {
    Fixture f;
    Peer peer;
    Pip device(f, f, peer.local, false, dir);
    peer.start(DuringSetup);
    assert(!device.start(NBT_HUD_277_160));
    peer.expect({2, 3, 101});
    assert(!device.pending());
    f.state = Vehicle::Driving;
    peer.start(DuringPost);
    assert(device.start(NBT_HUD_277_160));
    std::vector<uint8_t> pixels(nbt_hud_video_bytes(NBT_HUD_277_160));
    assert(device.write(pixels.data(), pixels.size()));
    peer.switchSink();
    // TCP delivery can outlast the sender's local wake-up.
    for (unsigned i = 0; i < 200 && device.service(); ++i) {
        usleep(1000);
    }
    assert(!device.write(pixels.data(), pixels.size()));
    assert(device.close(Finish::ClearOwnFrame) && !device.pending() && !f.blanks);
    peer.expect({2, 3, 101, 9, 10, 11, 10, 10, 12, 4, 102});
}

void interruptedEnd(const char *dir, Scenario first, Scenario next) {
    Fixture f;
    Peer peer;
    {
        Pip device(f, f, peer.local, false, dir);
        peer.start(first);
        assert(device.start(NBT_HUD_277_160));
        if (first != Interrupted) {
            assert(device.close(Finish::ClearOwnFrame) && device.pending());
            assert(!device.start(NBT_HUD_277_160));
        } // Dropping the device without a stop models renderer death.
    }
    if (first == Interrupted) {
        peer.expect({2, 3, 101, 9, 10, 11, 10, 10, 12, 4, 102});
    } else {
        peer.expect({2, 3, 101, 9, 10, 11, 10, 10, 12, 4, 102, 11, 107});
    }
    Pip restarted(f, f, peer.local, false, dir);
    std::unique_ptr<Instruments> gauges(new (std::nothrow) Instruments());
    Instruments *panel = gauges.get();
    auto driver = nbt::process::pipDisplay(std::move(gauges), f, restarted, false);
    assert(restarted.pending() && !driver->settled());
    nbt_hud_packet p = {};
    p.frame = nbt_hud_make(NBT_HUD_DRIVE, timeMs(), 3200, 6);
    f.state = Vehicle::Unknown;
    assert(driver->tick(p, timeMs()) && !panel->rpm && !driver->settled());
    f.state = first == Missed ? Vehicle::Driving : Vehicle::Parked;
    if (next == Interrupted) {
        p.frame = nbt_hud_make(NBT_HUD_YIELD, timeMs());
        assert(driver->tick(p, timeMs()) && driver->settled() && !panel->rpm);
        return;
    }
    peer.start(next);
    assert(driver->tick(p, timeMs()) && !panel->rpm);
    if (next == Changed) {
        peer.expect({});
    } else if (next == Replaced) {
        peer.expect({2});
    } else {
        peer.expect({2, 11, 107, 105, 100, 12, 4, 9});
    }
    assert(driver->settled() && !f.blanks);
    assert(driver->tick(p, timeMs()) && panel->rpm == 3200);
}
void revokedEnd(const char *dir) {
    Fixture f;
    Peer peer;
    PictureEnd record(dir, false);
    assert(record.remember(NBT_HUD_277_160, 200));
    Pip restarted(f, f, peer.local, false, dir);
    assert(restarted.pending());
    revokePicture(dir);
    restarted.recover();
    assert(!restarted.pending());
    for (Vehicle event :
         {Vehicle::ParkingView, Vehicle::FactoryNavigation, Vehicle::OtherProducer}) {
        assert(record.remember(NBT_HUD_277_160, 200));
        Pip pending(f, f, peer.local, false, dir);
        f.state = event;
        pending.recover();
        assert(!pending.pending());
    }
    assert(record.remember(NBT_HUD_460_237, 200));
    assert(!PictureEnd(dir, false).target());
    char path[256];
    assert(!nbt::gui::appRecordPath(dir, "display", "pipend", path, sizeof(path)));
    char invalid[15] = {1, 1};
    assert(!nbt::gui::shmemWriteLine(path, invalid, sizeof(invalid)));
    assert(!PictureEnd(dir, false).target());
}
} // namespace

void sessionTests() {
    char dir[] = "/tmp/pip-test-XXXXXX";
    assert(mkdtemp(dir));
    selectionChanged(dir);
    interruptedEnd(dir, Missed, Normal);
    interruptedEnd(dir, Late, Normal);
    for (Scenario next : {Normal, Changed, Replaced, Interrupted}) {
        interruptedEnd(dir, Interrupted, next);
    }
    revokedEnd(dir);
    assert(!rmdir(dir));
}
