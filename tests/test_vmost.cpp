// SPDX-License-Identifier: MPL-2.0
// EntryNav2's MOST client (nbt/most/vmost.hpp) against a stand-in for BMW's library.
#include "nbt/core/mutex.hpp"
#include "nbt/dsi.h"
#include "nbt/most.h"
#include "nbt/platform/unit.hpp"

#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <time.h>
#include <vector>

namespace {

struct Message {
    uint16_t device;
    uint8_t fblock, inst;
    uint16_t function;
    uint32_t op;
    uint16_t length;
    uint8_t *data;
    uint32_t channel;
};
struct Given {
    uint32_t id;
    std::vector<unsigned char> payload;
};

// What the client has given and taken; made at its first use.
struct Seen {
    nbt::core::Mutex lock;
    std::vector<Given> given;
    std::string sent;
};
Seen &seen() {
    static Seen all;
    return all;
}
int attachments = 0, detachments = 0;
void (*take)(char *, size_t);

void attached(void *) {
    nbt::core::LockGuard guard(seen().lock);
    ++attachments;
    unsigned char payload[96];
    const long length = nbt_most_register_client("TEST", payload, sizeof(payload));
    assert(!nbt_dsi_request(NBT_MOST_REQ_REGISTER_CLIENT, payload, static_cast<size_t>(length)));
    assert(!nbt_dsi_notify(NBT_MOST_ATTR_REGISTRY));
}
void detached(void *) {
    nbt::core::LockGuard guard(seen().lock);
    ++detachments;
}
void data(uint32_t id, const unsigned char *payload, uint32_t length, void *) {
    nbt::core::LockGuard guard(seen().lock);
    seen().given.push_back({id, std::vector<unsigned char>(payload, payload + length)});
}

template <typename Check> bool waitFor(Check check) {
    for (int i = 0; i < 600; ++i) {
        if (check()) {
            return true;
        }
        const struct timespec step = {0, 10 * 1000000};
        nanosleep(&step, NULL);
    }
    fprintf(stderr, "sent so far:\n%s", seen().sent.c_str());
    return false;
}
bool wasSent(const char *line) {
    char fresh[4096];
    take(fresh, sizeof(fresh));
    seen().sent += fresh;
    return seen().sent.find(std::string(line) + "\n") != std::string::npos;
}
bool next(uint32_t id, std::vector<unsigned char> &payload) {
    nbt::core::LockGuard guard(seen().lock);
    for (size_t i = 0; i < seen().given.size(); ++i) {
        if (seen().given[i].id == id) {
            payload = seen().given[i].payload;
            seen().given.erase(seen().given.begin() + static_cast<long>(i));
            return true;
        }
    }
    return false;
}

} // namespace

int main(int, char **argv) {
    nbt::platform::selectUnit(nbt::platform::kEntryNav2);
    const std::string path =
        std::string(argv[0]).substr(0, std::string(argv[0]).rfind('/')) + "/libfake_vmost.so";
    void *library = dlopen(path.c_str(), RTLD_NOW);
    assert(library);
    void (*say)(const Message *);
    *reinterpret_cast<void **>(&take) = dlsym(library, "fake_take");
    *reinterpret_cast<void **>(&say) = dlsym(library, "fake_say");
    int *connected = static_cast<int *>(dlsym(library, "connected"));
    assert(take && say && connected);

    const nbt_dsi_handlers handlers = {attached, detached, data, NULL, NULL};
    assert(nbt_dsi_request(NBT_MOST_REQ_REGISTER_CLIENT, NULL, 0) == -1); // not started
    assert(!nbt_dsi_start(path.c_str(), &handlers));
    assert(nbt_dsi_start(path.c_str(), &handlers) == -1); // one connection per process

    // The daemon comes up later than the manager: tried again.
    std::vector<unsigned char> payload;
    uint32_t client = 0;
    uint16_t address = 0;
    assert(waitFor([&] { return next(NBT_MOST_INFO_CLIENT, payload); }));
    assert(wasSent("refused") && wasSent("connect") && wasSent("shadow 02.00"));
    assert(!nbt_most_client_reply(payload.data(), payload.size(), &client, &address));
    assert(client == 1 && address == 0x0100);
    // Who is on the bus: the ring's first node is asked, then every node, until one answers.
    assert(waitFor([] { return wasSent("send 0400 02.00.A01.1"); }));
    assert(waitFor([] { return wasSent("send 03C8 02.00.A01.1"); }));

    const uint16_t keys[] = {0xe501, 0xe503, 0x150c};
    unsigned char out[128];
    long length = nbt_most_register_controls(client, keys, 3, out, sizeof(out));
    assert(!nbt_dsi_request(NBT_MOST_REQ_REGISTER_CONTROLS, out, static_cast<size_t>(length)));
    assert(waitFor([] { return wasSent("shadow E5.03") && wasSent("shadow 15.0C"); }));
    assert(!wasSent("send 0101 E5.03.001.0 01 FF FF 0C 46 0C 47 0C 4F")); // no address yet

    uint8_t bus[] = {0x01, 0x01, 0xe5, 0x03, 0x01, 0x22, 0xe0, 0x00};
    const Message registry = {0x0400, 0x02, 0x00, 0xa01, 12, sizeof(bus), bus, 0};
    say(&registry);
    assert(waitFor([&] { return next(NBT_MOST_ATTR_REGISTRY, payload); }));
    nbt_most_registry_entry entries[4];
    assert(nbt_most_registry(payload.data(), payload.size(), entries, 4) == 2);
    assert(entries[0].first == 0x0101 && entries[0].key == 0xe503);
    assert(entries[1].first == 0x0122 && entries[1].key == 0xe000);
    // The controller that is there is asked for its reports, as iDrive asks; no other.
    assert(waitFor([] { return wasSent("send 0101 E5.03.001.0 01 FF FF 0C 46 0C 47 0C 4F"); }));
    assert(seen().sent.find("E5.01.001") == std::string::npos);
    // Back on the bus, it has forgotten: asked again.
    seen().sent.clear();
    say(&registry);
    assert(waitFor([] { return wasSent("send 0101 E5.03.001.0 01 FF FF 0C 46 0C 47 0C 4F"); }));

    // Its report, as DSYSMOSTServer would hand it over.
    while (next(NBT_MOST_INFO_MESSAGE, payload)) {
    }
    uint8_t turn[] = {0, 0, 0x65, 0, 0, 0, 0, 0};
    Message report = {0x0101, 0xe5, 0x03, 0xc46, 12, sizeof(turn), turn, 0};
    say(&report);
    nbt_most_message message;
    assert(next(NBT_MOST_INFO_MESSAGE, payload));
    assert(nbt_most_parse_any(payload.data(), payload.size(), &message) == NBT_MOST_NORMAL);
    assert(message.src == 0x0101 && message.fblock == 0xe5 && message.inst == 3 &&
           message.fkt == 0xc46 && message.op == 12 && message.length == sizeof(turn) &&
           !memcmp(message.data, turn, sizeof(turn)));
    report.channel = 1; // not a control message
    say(&report);
    report.channel = 0;
    report.data = NULL; // nothing behind its length
    say(&report);
    assert(!next(NBT_MOST_INFO_MESSAGE, payload));

    // Sending; "no reports any more" would end iDrive's own, whose address is ours.
    const unsigned char value[] = {0x12, 0x34};
    length = nbt_most_process_message(client, address, 0x0122, 0xe0, 0, 0x200, 2, 0, value, 2, out,
                                      sizeof(out));
    assert(!nbt_dsi_request(NBT_MOST_REQ_PROCESS_MESSAGE, out, static_cast<size_t>(length)));
    assert(wasSent("send 0122 E0.00.200.2 12 34"));
    const unsigned char clear[] = {3, 0x01, 0x00, 0x02, 0x00};
    length = nbt_most_process_message(client, address, 0x0122, 0xe0, 0, 1, 0, 0, clear, 5, out,
                                      sizeof(out));
    assert(!nbt_dsi_request(NBT_MOST_REQ_PROCESS_MESSAGE, out, static_cast<size_t>(length)));
    assert(!wasSent("send 0122 E0.00.001.0 03 01 00 02 00"));
    assert(nbt_dsi_request(NBT_MOST_REQ_PROCESS_MESSAGE, out, 10) == -1);
    assert(!nbt_dsi_notify(NBT_MOST_ATTR_COMM_STATE));
    assert(waitFor([&] { return next(NBT_MOST_ATTR_COMM_STATE, payload); }));
    assert(payload.size() == 4 && payload[0] == NBT_MOST_COMM_OK);

    // The daemon gone and back.
    __atomic_store_n(connected, 0, __ATOMIC_SEQ_CST);
    assert(waitFor([] {
        nbt::core::LockGuard guard(seen().lock);
        return detachments == 1;
    }));
    assert(nbt_dsi_notify(NBT_MOST_ATTR_COMM_STATE) == -1);
    assert(waitFor([] {
        nbt::core::LockGuard guard(seen().lock);
        return attachments == 2;
    }));
    assert(waitFor([&] { return next(NBT_MOST_INFO_CLIENT, payload); }));
    puts("vmost: OK");
    return 0;
}
