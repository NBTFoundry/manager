// SPDX-License-Identifier: MPL-2.0
// Reader keys: each reads one application's page for a paired phone while it is locked
// (PROTOCOL.md "Reader keys"). Kept apart from the trust records, which an older manager reads
// strictly; a reader counts only while its phone is paired.
#include "nbt/crypto/ec_public_key.hpp"
#include "nbt/package.h"
#include "nbt/storage/path_open.hpp"
#include "nbt/storage/phone_store.hpp"
#include "nbt/util.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace storage {
namespace {
const char kHeader[] = "NBTREADERS1\n";
const size_t kHeaderSize = sizeof(kHeader) - 1;
// "<phone id>\t<application>\t<key>\n"
const size_t kLineMax = 64 + 1 + NBT_ID_MAX + 1 + 130 + 1;
const size_t kTextSize = kHeaderSize + 4 * kLineMax + 2;

bool parseLine(char *line, PhoneReader &reader) {
    char *app = strchr(line, '\t');
    char *key = app ? strchr(app + 1, '\t') : NULL;
    unsigned char phone[32];
    if (!key) {
        return false;
    }
    *app++ = 0;
    *key++ = 0;
    if (strlen(line) != 64 || nbt_hex_decode(line, phone, sizeof(phone)) ||
        !nbt_token_valid(app, NBT_ID_MAX, 0) || strlen(key) != 130 ||
        nbt_hex_decode(key, reader.key, sizeof(reader.key)) ||
        !crypto::EcPublicKey::valid(reader.key) ||
        !crypto::EcPublicKey::id(reader.key, reader.id)) {
        return false;
    }
    strcpy(reader.phone, line);
    strcpy(reader.app, app);
    return true;
}
} // namespace

int PhoneStore::readers(PhoneReader output[4]) {
    core::Result<core::UniqueFd> fd =
        root_.open(NBT_FS_PHONE_READERS, "manager", NULL, NBT_FS_READ);
    if (!fd.ok()) {
        return errno == ENOENT ? 0 : -1;
    }
    char text[kTextSize];
    size_t used = 0;
    for (;;) {
        const ssize_t n = ::read(fd.value().get(), text + used, sizeof(text) - 1 - used);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            return -1;
        }
        if (!n) {
            break;
        }
        used += static_cast<size_t>(n);
        if (used == sizeof(text) - 1) {
            return -1;
        }
    }
    text[used] = 0;
    if (used < kHeaderSize || memchr(text, 0, used) || memcmp(text, kHeader, kHeaderSize)) {
        return -1;
    }
    int count = 0;
    for (char *line = text + kHeaderSize; *line;) {
        char *end = strchr(line, '\n');
        if (!end || count == 4) {
            return -1;
        }
        *end = 0;
        if (!parseLine(line, output[count])) {
            return -1;
        }
        for (int i = 0; i < count; ++i) {
            if (!strcmp(output[i].phone, output[count].phone)) {
                return -1;
            }
        }
        ++count;
        line = end + 1;
    }
    return count;
}

bool PhoneStore::findReader(const char *id, PhoneReader &output) {
    PhoneReader all[4];
    Phone phone;
    const int count = readers(all);
    for (int i = 0; i < count; ++i) {
        if (!strcmp(all[i].id, id)) {
            output = all[i];
            return find(output.phone, phone);
        }
    }
    return false;
}

// Caller holds the phones lock. Readers of phones no longer paired go too.
bool PhoneStore::storeReader(const char *phone, const PhoneReader *reader) {
    PhoneReader all[4];
    Phone paired;
    int count = readers(all);
    char text[kTextSize], hex[131];
    strcpy(text, kHeader);
    size_t used = kHeaderSize;
    bool changed = count < 0; // unreadable: started over, no reader is trusted from it
    for (int i = 0;; ++i) {   // those kept, then the new one
        const PhoneReader *entry = i < count ? &all[i] : NULL;
        if (entry && (!strcmp(entry->phone, phone) || !find(entry->phone, paired))) {
            changed = true;
            continue;
        }
        if (!entry) {
            entry = reader;
            if (!entry) {
                break;
            }
            changed = true;
        }
        if (nbt_hex(entry->key, sizeof(entry->key), hex, sizeof(hex))) {
            return false;
        }
        const int n = snprintf(text + used, sizeof(text) - used, "%s\t%s\t%s\n", entry->phone,
                               entry->app, hex);
        if (n < 0 || static_cast<size_t>(n) >= sizeof(text) - used) {
            return false;
        }
        used += static_cast<size_t>(n);
        if (entry == reader) {
            break;
        }
    }
    return !changed || replace(NBT_FS_PHONE_READERS_NEXT, NBT_FS_PHONE_READERS, NULL, text);
}

bool PhoneStore::setReader(const char *phone, const char *app, const unsigned char key[65]) {
    PhoneReader reader, all[4];
    Phone paired;
    memset(&reader, 0, sizeof(reader));
    core::UniqueFd lock(
        SafePathOpen::lockNonBlocking(root_.legacy(), NBT_FS_PHONES_LOCK, "manager"));
    if (!lock.valid() || !find(phone, paired)) {
        return false;
    }
    if (!key) {
        return storeReader(phone, NULL);
    }
    if (!nbt_token_valid(app, NBT_ID_MAX, 0) || !crypto::EcPublicKey::valid(key) ||
        !crypto::EcPublicKey::id(key, reader.id)) {
        return false;
    }
    strcpy(reader.phone, phone);
    strcpy(reader.app, app);
    memcpy(reader.key, key, sizeof(reader.key));
    const int count = readers(all);
    for (int i = 0; i < count; ++i) { // asked again: the flash is written only on a change
        if (!strcmp(all[i].phone, phone) && !strcmp(all[i].id, reader.id) &&
            !strcmp(all[i].app, app)) {
            return true;
        }
    }
    return storeReader(phone, &reader);
}
} // namespace storage
} // namespace nbt
