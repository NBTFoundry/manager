// SPDX-License-Identifier: MPL-2.0
#include "nbt/model/installed_record.hpp"

#include "nbt/bundled.h"
#include "nbt/core/text.hpp"
#include "nbt/signers.h"
#include "nbt/util.h"

#include <errno.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace model {
namespace {

bool validVersion(const char *s) {
    return nbt_token_valid(s, NBT_VERSION_MAX, NBT_TOKEN_UPPER | NBT_TOKEN_DOT) != 0;
}

bool validHash(const char *s) {
    unsigned char value[32];
    return s && !nbt_hex_decode(s, value, sizeof(value));
}

} // namespace

int InstalledRecord::writeAll(int fd, const void *data, size_t size) {
    const unsigned char *p = static_cast<const unsigned char *>(data);
    while (size) {
        const ssize_t w = write(fd, p, size);
        if (w < 0 && errno == EINTR) {
            continue;
        }
        if (w <= 0) {
            return -1;
        }
        p += w;
        size -= static_cast<size_t>(w);
    }
    return 0;
}

int InstalledRecord::readText(nbt_fs *fs, nbt_fs_path_kind kind, const char *app, char *text,
                              size_t size) {
    size_t used = 0;
    if (size < 2) {
        errno = EINVAL;
        return -1;
    }
    const int fd = nbt_fs_open(fs, kind, app, NULL, NBT_FS_READ);
    if (fd < 0) {
        return -1;
    }
    while (used < size - 1) {
        const ssize_t n = read(fd, text + used, size - 1 - used);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            close(fd);
            return -1;
        }
        if (!n) {
            break;
        }
        used += static_cast<size_t>(n);
    }
    char extra = 0;
    ssize_t n = 0;
    do {
        n = read(fd, &extra, 1);
    } while (n < 0 && errno == EINTR);
    close(fd);
    if (n != 0 || memchr(text, 0, used)) {
        errno = EINVAL;
        return -1;
    }
    text[used] = 0;
    return 0;
}

int InstalledRecord::atomicText(nbt_fs *fs, const char *app, nbt_fs_path_kind next,
                                nbt_fs_path_kind target, const char *text) {
    const int fd = nbt_fs_open(fs, next, app, NULL, NBT_FS_CREATE);
    if (fd < 0) {
        return -1;
    }
    if (writeAll(fd, text, strlen(text)) || fsync(fd) ||
        nbt_fs_rename(fs, next, target, app, NULL) || fsync(fd) || nbt_fs_barrier(fs, app, NULL)) {
        const int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    return close(fd);
}

int InstalledRecord::parseFields(char **cursor, const char *prefix, nbt_installed *record,
                                 unsigned level) {
    char name[32];
    uint64_t value = 0;
    memset(record, 0, sizeof(*record));
    if (snprintf(name, sizeof(name), "%ssequence", prefix) >= static_cast<int>(sizeof(name))) {
        return -1;
    }
    char *s = nbt_field(cursor, name);
    if (!s || strlen(s) != 20 || nbt_parse_u64(s, &value, 1) || !value) {
        return -1;
    }
    record->sequence = static_cast<unsigned long long>(value);
    snprintf(name, sizeof(name), "%shighwater", prefix);
    s = nbt_field(cursor, name);
    if (!s || strlen(s) != 20 || nbt_parse_u64(s, &value, 1) || value < record->sequence) {
        return -1;
    }
    record->highwater = static_cast<unsigned long long>(value);
    snprintf(name, sizeof(name), "%sversion", prefix);
    s = nbt_field(cursor, name);
    if (!validVersion(s)) {
        return -1;
    }
    memcpy(record->version, s, strlen(s) + 1);
    snprintf(name, sizeof(name), "%ssha256", prefix);
    s = nbt_field(cursor, name);
    if (!validHash(s)) {
        return -1;
    }
    memcpy(record->sha256, s, 65);
    if (level > 1 && nbt_bridge_requirement_parse(cursor, prefix, &record->bridge)) {
        return -1;
    }
    snprintf(name, sizeof(name), "%sassets", prefix);
    const size_t n = strlen(name);
    if (level < 7 || strncmp(*cursor, name, n) || (*cursor)[n] != '=') {
        return 0;
    }
    s = nbt_field(cursor, name);
    if (!validHash(s)) {
        return -1;
    }
    memcpy(record->assets, s, 65);
    return 0;
}

int InstalledRecord::formatAssets(const nbt_installed *record, const char *prefix, char *out,
                                  size_t size) {
    const int n = record->assets[0] ? snprintf(out, size, "%sassets=%s\n", prefix, record->assets)
                                    : snprintf(out, size, "%s", "");
    return n < 0 || static_cast<size_t>(n) >= size ? -1 : n;
}

// 1 no bridge, 2 bridge, 3 with a MOST policy, 4 with a files policy, 5 with
// car data or network rules, 6 with a diagnostics policy, 7 with asset files, 8
// with a SOME/IP policy, 9 with a DSI policy, 10 with a tap policy (a release
// before bridge 1.5, 1.6 or 1.8, before assets or before bridge 1.18, 1.19 or
// 1.21, refuses level 4, 5, 6, 7, 8, 9 or 10, rather than drop the policy or
// the files; one before 1.21 reads one digit only).
unsigned InstalledRecord::recordLevel(const nbt_installed *record) {
    return record->bridge.tap[0]                            ? 10
           : record->bridge.dsi[0]                          ? 9
           : record->bridge.someip[0]                       ? 8
           : record->assets[0]                              ? 7
           : record->bridge.diag[0]                         ? 6
           : record->bridge.cds[0] || record->bridge.net[0] ? 5
           : record->bridge.files[0]                        ? 4
           : record->bridge.most[0]                         ? 3
                                                            : (record->bridge.major ? 2 : 1);
}

int InstalledRecord::levelOf(const char *text, const char *magic) {
    const size_t n = strlen(magic);
    if (strncmp(text, magic, n) || text[n] < '1' || text[n] > '9') {
        return -1;
    }
    if (text[n + 1] == '\n') {
        return text[n] - '0';
    }
    // Two digits from level 10 on.
    if (text[n] != '1' || text[n + 1] != '0' || text[n + 2] != '\n') {
        return -1;
    }
    return 10;
}

char *InstalledRecord::afterLevel(char *text) {
    char *end = strchr(text, '\n');
    return end ? end + 1 : text + strlen(text);
}

int InstalledRecord::writeRecord(nbt_fs *fs, const char *app, const nbt_installed *record) {
    char text[512 + NBT_BRIDGE_TEXT_MAX];
    if (nbt_tx_record_format(record, text, sizeof(text)) < 0) {
        errno = EINVAL;
        return -1;
    }
    return atomicText(fs, app, NBT_FS_RECORD_NEXT, NBT_FS_RECORD, text);
}

int InstalledRecord::profileCompat(nbt_fs *fs, const char *app, char out[NBT_ID_MAX + 1]) {
    char signer[65];
    return profileRead(fs, app, out, signer);
}

int InstalledRecord::profileRead(nbt_fs *fs, const char *app, char compat[NBT_ID_MAX + 1],
                                 char signer[65]) {
    char text[192];
    if (readText(fs, NBT_FS_PROFILE, app, text, sizeof(text)) || strncmp(text, "NBTAPP1\n", 8)) {
        return -1;
    }
    char *p = text + 8;
    char *value = nbt_field(&p, "compat");
    if (!nbt_token_valid(value, NBT_ID_MAX, NBT_TOKEN_DOT)) {
        return -1;
    }
    memcpy(compat, value, strlen(value) + 1);
    signer[0] = 0;
    // The manager's own applications have the manager key's signature, and
    // only they (nbt/bundled.h, nbt/signers.h).
    const bool bundled = nbt_app_bundled(app) != 0;
    value = *p ? nbt_field(&p, "signer") : NULL;
    if (bundled || (value && !strcmp(value, NBT_SIGNER_MANAGER))) {
        const bool ok = bundled && value && !strcmp(value, NBT_SIGNER_MANAGER) && !*p;
        memcpy(signer, NBT_SIGNER_MANAGER, ok ? sizeof(NBT_SIGNER_MANAGER) : 1);
        return ok ? 0 : -1;
    }
    unsigned char id[32];
    if (!value) {
        return *p ? -1 : 0;
    }
    if (strlen(value) != 64 || nbt_hex_decode(value, id, sizeof(id)) || *p) {
        return -1;
    }
    for (size_t i = 0; i < 64; ++i) {
        if (value[i] >= 'A' && value[i] <= 'F') {
            return -1;
        }
    }
    memcpy(signer, value, 65);
    return 0;
}

int InstalledRecord::profileFormat(const char *compat, const char *signer, char *out, size_t size) {
    const int n = signer && signer[0]
                      ? snprintf(out, size, "NBTAPP1\ncompat=%s\nsigner=%s\n", compat, signer)
                      : snprintf(out, size, "NBTAPP1\ncompat=%s\n", compat);
    return n < 0 || static_cast<size_t>(n) >= size ? -1 : n;
}

core::Result<InstalledRecord> InstalledRecord::parse(core::Span<const char> text) {
    char copy[512 + NBT_BRIDGE_TEXT_MAX];
    InstalledRecord result;
    if (!text.data() || !core::copyTerminated(core::StringRef(text.data(), text.size()),
                                              core::Span<char>(copy, sizeof(copy)))
                             .ok()) {
        return core::Result<InstalledRecord>::failure(
            core::Status::error(EINVAL, "invalid installed record size"));
    }
    if (nbt_tx_record_parse(copy, &result.value_)) {
        return core::Result<InstalledRecord>::failure(
            core::Status::error(EINVAL, "invalid installed record"));
    }
    return core::Result<InstalledRecord>::success(result);
}

core::Result<InstalledRecord> InstalledRecord::load(const storage::ManagedRoot &root,
                                                    const char *app) {
    InstalledRecord result;
    if (!root.valid() ||
        nbt_tx_installed(const_cast<nbt_fs *>(root.legacy()), app, &result.value_)) {
        return core::Result<InstalledRecord>::failure(
            core::Status::fromErrno("installed record load failed"));
    }
    return core::Result<InstalledRecord>::success(result);
}

core::Result<size_t> InstalledRecord::format(core::Span<char> output) const {
    const int result = nbt_tx_record_format(&value_, output.data(), output.size());
    if (result < 0) {
        return core::Result<size_t>::failure(
            core::Status::error(EINVAL, "invalid installed record or output size"));
    }
    return core::Result<size_t>::success(static_cast<size_t>(result));
}

} // namespace model
} // namespace nbt

int nbt_tx_record_parse(char *text, nbt_installed *record) {
    if (!text || !record) {
        return -1;
    }
    const int level = nbt::model::InstalledRecord::levelOf(text, "NBTSTATE");
    if (level < 0) {
        return -1;
    }
    char *cursor = nbt::model::InstalledRecord::afterLevel(text);
    if (nbt::model::InstalledRecord::parseFields(&cursor, "", record,
                                                 static_cast<unsigned>(level)) ||
        *cursor ||
        nbt::model::InstalledRecord::recordLevel(record) != static_cast<unsigned>(level)) {
        return -1;
    }
    return 0;
}

int nbt_tx_record_format(const nbt_installed *record, char *text, size_t size) {
    char bridge[NBT_BRIDGE_TEXT_MAX];
    char assets[80];
    if (!record || !text ||
        nbt_bridge_requirement_format(&record->bridge, "", bridge, sizeof(bridge)) < 0 ||
        nbt::model::InstalledRecord::formatAssets(record, "", assets, sizeof(assets)) < 0) {
        return -1;
    }
    const int n = snprintf(
        text, size, "NBTSTATE%u\nsequence=%020llu\nhighwater=%020llu\nversion=%s\nsha256=%s\n%s%s",
        nbt::model::InstalledRecord::recordLevel(record), record->sequence, record->highwater,
        record->version, record->sha256, bridge, assets);
    return (n < 0 || static_cast<size_t>(n) >= size) ? -1 : n;
}

int nbt_tx_installed(nbt_fs *fs, const char *app, nbt_installed *record) {
    char text[512 + NBT_BRIDGE_TEXT_MAX];
    if (nbt::model::InstalledRecord::readText(fs, NBT_FS_RECORD, app, text, sizeof(text)) ||
        nbt_tx_record_parse(text, record)) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}
