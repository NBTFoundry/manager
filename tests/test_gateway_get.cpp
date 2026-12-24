// SPDX-License-Identifier: MPL-2.0
/* Read-only tyre Gets to the head unit's gateway (nbt/most/gateway_get.hpp).
 * Each test first sends the allowed Get, which the ring-only rule alone
 * refuses (NO_DESTINATION). */
#include "nbt/most/most_session.hpp"
#include "nbt/most_policy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

namespace {

/* An application session with the link up and the registry listing 05.00 at
 * 0x5000 (the gateway) and A0.01 at 0x0102 (a ring node). */
void attach(nbt::most::MostSession &session, const char *rules) {
    nbt_most_policy policy;
    CHECK(!nbt_most_policy_parse(rules, &policy));
    CHECK(session.configure("tyres", &policy));
    const unsigned char client[] = {7, 0, 0, 0, 0x34, 0x12};
    uint32_t id = 0;
    CHECK(session.acceptClientReply(client, sizeof(client), &id) == nbt::most::ClientAccepted);
    nbt_most_wire_state state;
    session.updateLink(NBT_MOST_LINK_UP, &state);
    const unsigned char registry[] = {2, 0, 0, 0, 0x00, 0x50, 0x00, 0x05, 0x02, 0x01, 0x01, 0xa0};
    uint8_t record[32];
    CHECK(session.updateRegistry(registry, sizeof(registry), record, sizeof(record)) > 0);
}

uint8_t send(nbt::most::MostSession &session, uint8_t fblock, uint8_t inst, uint16_t fkt,
             uint8_t op, size_t length, uint64_t now, uint16_t dst = 0) {
    nbt_most_wire_message message;
    memset(&message, 0, sizeof(message));
    const uint8_t data[2] = {1, 2};
    message.fblock = fblock;
    message.inst = inst;
    message.fkt = fkt;
    message.op = op;
    message.dst = dst;
    message.data = length ? data : NULL;
    message.length = length;
    uint8_t record[NBT_MOST_WIRE_RECORD_MAX];
    const long n =
        nbt_most_wire_encode_message(NBT_MOST_WIRE_SEND, &message, record, sizeof(record));
    CHECK(n > 0);
    const unsigned char *payload = NULL;
    size_t payloadLength = 0;
    return session.prepareSend(record, static_cast<size_t>(n), now, &payload, &payloadLength);
}

const char kTyres[] = "tx:05.00.C02,tx:05.00.C09,tx:05.00.C03,tx:A0.01.*,tx:05.01.C02";

void test_allowed_get_to_the_gateway_goes_out() {
    nbt::most::MostSession session;
    attach(session, kTyres);
    CHECK(send(session, 0x05, 0x00, 0xc02, 1, 0, 1000) == NBT_MOST_SENT);
    CHECK(send(session, 0x05, 0x00, 0xc09, 1, 0, 1000) == NBT_MOST_SENT);
    CHECK(send(session, 0x05, 0x00, 0xc02, 1, 0, 3000, 0x5000) == NBT_MOST_SENT); // dst named
    CHECK(send(session, 0xa0, 0x01, 0x400, 0, 2, 3000) == NBT_MOST_SENT); // the ring as before
}

void test_everything_else_to_the_gateway_still_refused() {
    nbt::most::MostSession session;
    attach(session, kTyres);
    CHECK(send(session, 0x05, 0x00, 0xc02, 1, 0, 1000) == NBT_MOST_SENT);
    CHECK(send(session, 0x05, 0x00, 0xc09, 0, 0, 5000) == NBT_MOST_NO_DESTINATION); // a Set
    CHECK(send(session, 0x05, 0x00, 0xc09, 2, 0, 5000) == NBT_MOST_NO_DESTINATION); // SetGet
    CHECK(send(session, 0x05, 0x00, 0xc09, 1, 2, 5000) == NBT_MOST_NO_DESTINATION); // data
    CHECK(send(session, 0x05, 0x00, 0xc03, 1, 0, 5000) == NBT_MOST_NO_DESTINATION); // another fkt
    CHECK(send(session, 0x05, 0x01, 0xc02, 1, 0, 5000) == NBT_MOST_NO_DESTINATION); // another inst
    CHECK(send(session, 0x05, 0x00, 0xc09, 1, 0, 5000, 0x5001) == NBT_MOST_NO_DESTINATION);
    CHECK(send(session, 0x05, 0x00, 0xc09, 1, 0, 5000, 0xffff) == NBT_MOST_NO_DESTINATION);
}

void test_another_fblock_at_the_gateway_refused() {
    nbt::most::MostSession session;
    attach(session, "tx:05.00.C02,tx:A0.00.*");
    const unsigned char registry[] = {2, 0, 0, 0, 0x00, 0x50, 0x00, 0x05, 0x00, 0x50, 0x00, 0xa0};
    uint8_t record[32];
    CHECK(session.updateRegistry(registry, sizeof(registry), record, sizeof(record)) > 0);
    CHECK(send(session, 0x05, 0x00, 0xc02, 1, 0, 1000) == NBT_MOST_SENT);
    CHECK(send(session, 0xa0, 0x00, 0xc02, 1, 0, 5000) == NBT_MOST_NO_DESTINATION);
}

void test_undeclared_app_refused() {
    nbt::most::MostSession declared;
    attach(declared, kTyres);
    CHECK(send(declared, 0x05, 0x00, 0xc09, 1, 0, 1000) == NBT_MOST_SENT);
    nbt::most::MostSession other;
    attach(other, "tx:05.00.C09,tx:A0.01.*");
    CHECK(send(other, 0x05, 0x00, 0xc09, 1, 0, 1000) == NBT_MOST_SENT);
    CHECK(send(other, 0x05, 0x00, 0xc02, 1, 0, 1000) == NBT_MOST_NOT_ALLOWED);
}

void test_rate_limit_holds() {
    nbt::most::MostSession session;
    attach(session, kTyres);
    CHECK(send(session, 0x05, 0x00, 0xc02, 1, 0, 10000) == NBT_MOST_SENT);
    CHECK(send(session, 0x05, 0x00, 0xc02, 1, 0, 10999) == NBT_MOST_BUSY);
    CHECK(send(session, 0x05, 0x00, 0xc09, 1, 0, 10999) == NBT_MOST_SENT); // per function
    CHECK(send(session, 0x05, 0x00, 0xc02, 1, 0, 11000) == NBT_MOST_SENT);
    CHECK(send(session, 0x05, 0x00, 0xc02, 1, 0, 9000) == NBT_MOST_BUSY); // clock went back
    unsigned sent = 0;
    for (uint64_t t = 20000; t < 80000; t += 100) {
        sent += send(session, 0x05, 0x00, 0xc02, 1, 0, t) == NBT_MOST_SENT ? 1u : 0u;
    }
    CHECK(sent == 60);              // 60 s at 10 tries a second: one a second
    nbt::most::MostSession another; // its own budget
    attach(another, kTyres);
    CHECK(send(another, 0x05, 0x00, 0xc02, 1, 0, 79950) == NBT_MOST_SENT);
}

} // namespace

int main() {
    test_allowed_get_to_the_gateway_goes_out();
    test_everything_else_to_the_gateway_still_refused();
    test_another_fblock_at_the_gateway_refused();
    test_undeclared_app_refused();
    test_rate_limit_holds();
    puts("gateway get tests passed");
    return 0;
}
