// SPDX-License-Identifier: MPL-2.0
// /v1/reader: the key with which a paired phone reads one application's page while it is locked
// (PROTOCOL.md "Reader keys"). It can do less than the key that asks, so the car has no prompt.
#include "nbt/package.h"
#include "nbt/crypto/ec_public_key.hpp"
#include "nbt/util.h"
#include "nbt/worker/phone_routes.hpp"
#include <stdio.h>
#include <string.h>
namespace nbt {
namespace worker {
int phoneReader(storage::PhoneStore &phones, const char *key, const char *body,
                core::Span<char> out) {
    char copy[256], id[65];
    unsigned char point[65];
    storage::Phone phone;
    storage::PhoneReader other;
    if (!body || strlen(body) >= sizeof(copy) || strncmp(body, "NBTREAD1\n", 9)) {
        return 400;
    }
    strcpy(copy, body);
    char *cursor = copy + 9;
    const char *app = nbt_field(&cursor, "app"), *hex = nbt_field(&cursor, "key");
    if (!app || !hex || *cursor || !nbt_token_valid(app, NBT_ID_MAX, 0) ||
        !strcmp(app, "manager")) {
        return 400;
    }
    if (hex[0]) {
        if (strlen(hex) != 130 || strspn(hex, "0123456789abcdef") != 130 ||
            nbt_hex_decode(hex, point, sizeof(point)) || !crypto::EcPublicKey::valid(point) ||
            !crypto::EcPublicKey::id(point, id) || phones.find(id, phone) ||
            (phones.findReader(id, other) && strcmp(other.phone, key))) {
            return 400;
        }
    }
    if (!phones.setReader(key, app, hex[0] ? point : NULL)) {
        return 503;
    }
    snprintf(out.data(), out.size(), "OK\n");
    return 200;
}
} // namespace worker
} // namespace nbt
