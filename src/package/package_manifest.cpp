// SPDX-License-Identifier: MPL-2.0
/* A package's header and manifest (nbt/package/package_manifest.hpp): what
 * peekApp, signedBy and verify read before the payload. */
#include "nbt/package/package_manifest.hpp"

#include "nbt/model/bridge.hpp"
#include "nbt/package/manifest_scanner.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/sdk/settings.hpp"
#include "nbt/settings.h"
#include "nbt/util.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace package {
namespace {

core::Status failure(const char *message) {
    return core::Status::error(EINVAL, message);
}

bool printable(const char *s, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (s[i] < 0x20 || s[i] > 0x7e) {
            return false;
        }
    }
    return true;
}

// 1-max printable ASCII characters without '|', and no space at either end.
bool trimmedField(const char *s, size_t length, size_t max) {
    return length && length <= max && printable(s, length) && !memchr(s, '|', length) &&
           s[0] != ' ' && s[length - 1] != ' ';
}

// "<label>|<value>": a label of 1-24 and a value of 1-64 characters.
bool propertyValid(const char *s) {
    const char *bar = strchr(s, '|');
    return bar && trimmedField(s, static_cast<size_t>(bar - s), NBT_PACKAGE_PROPERTY_LABEL_MAX) &&
           trimmedField(bar + 1, strlen(bar + 1), NBT_PACKAGE_PROPERTY_VALUE_MAX);
}

// 0-120 printable ASCII characters (an empty line separates paragraphs).
bool textValid(const char *s) {
    const size_t length = strlen(s);
    return length <= NBT_PACKAGE_TEXT_LINE_MAX && printable(s, length);
}

bool nextIs(const char *p, const char *name) {
    const size_t size = strlen(name);
    return !strncmp(p, name, size) && p[size] == '=';
}

bool number(char **p, const char *name, uint64_t min, uint64_t max, uint64_t *out) {
    const char *s = nbt_field(p, name);
    return s && !nbt_parse_u64(s, out, 0) && *out >= min && *out <= max;
}

// NBTMGR2's asset lines (PROTOCOL.md "Assets"), after stored_sha256: the
// executable's stored bytes (the archive's frame takes the rest), then the
// archive's size once decompressed, whole 512-byte blocks, and its digest.
bool parseAssets(char **p, nbt_package *out) {
    uint64_t executable = 0, size = 0;
    if (!number(p, "executable_stored", 1, out->stored_size - 1, &executable) ||
        !number(p, "assets_size", 1024, NBT_ASSETS_SIZE_MAX, &size) || size % 512) {
        return false;
    }
    const char *s = nbt_field(p, "assets_sha256");
    if (!s || nbt_hex_decode(s, out->assets_hash, sizeof(out->assets_hash))) {
        return false;
    }
    out->executable_stored = executable;
    out->assets_size = size;
    return true;
}

} // namespace

core::Status readPackageHead(int fd, const struct stat &st, unsigned char *header,
                             PackageHead *head) {
    if (lseek(fd, 0, SEEK_SET) < 0 ||
        !PackageStream::readExact(fd, core::Span<uint8_t>(header, kPackageHeaderSize)).ok()) {
        return failure("invalid package file");
    }
    if (memcmp(header, "NBTMGR", 6) || header[7] != '\n' || header[6] < '1' || header[6] > '9') {
        return failure("unknown package format");
    }
    head->format = static_cast<unsigned>(header[6] - '0');
    if (head->format > NBT_PACKAGE_FORMAT_MAX) {
        return failure("this package " NBT_NEWER_MANAGER);
    }
    head->manifestSize = PackageStream::be32(header + 8);
    head->storedSize = PackageStream::be64(header + 16);
    if (!head->manifestSize || head->manifestSize > NBT_MANIFEST_MAX ||
        PackageStream::be32(header + 12) != NBT_SIGNATURE_SIZE ||
        head->storedSize < (head->format == 1 ? 52u : 1u) || head->storedSize > NBT_PAYLOAD_MAX ||
        st.st_size < 0 ||
        static_cast<uint64_t>(st.st_size) !=
            kPackageHeaderSize + head->manifestSize + NBT_SIGNATURE_SIZE + head->storedSize) {
        return failure("invalid package lengths");
    }
    return core::Status();
}

core::Result<nbt_package> parsePackageManifest(char *manifest, const PackageHead &head) {
    nbt_package out;
    memset(&out, 0, sizeof(out));
    out.format = static_cast<uint8_t>(head.format);
    out.compression = head.format == 2 ? NBT_COMPRESSION_ZSTD : NBT_COMPRESSION_NONE;
    out.stored_size = head.storedSize;
    char *p = manifest;
    char *s = nbt_field(&p, "app");
    if (!nbt_token_valid(s, NBT_ID_MAX, 0)) {
        return core::Result<nbt_package>::failure(failure("invalid manifest"));
    }
    memcpy(out.app, s, strlen(s) + 1);
    s = nbt_field(&p, "package");
    unsigned char id[16];
    if (!s || nbt_hex_decode(s, id, sizeof(id))) {
        return core::Result<nbt_package>::failure(failure("invalid manifest"));
    }
    memcpy(out.package_id, s, strlen(s) + 1);
    s = nbt_field(&p, "version");
    if (!nbt_token_valid(s, NBT_VERSION_MAX, NBT_TOKEN_UPPER | NBT_TOKEN_DOT)) {
        return core::Result<nbt_package>::failure(failure("invalid manifest"));
    }
    memcpy(out.version, s, strlen(s) + 1);
    s = nbt_field(&p, "sequence");
    if (!s || nbt_parse_u64(s, &out.sequence, 0) || !out.sequence) {
        return core::Result<nbt_package>::failure(failure("invalid manifest"));
    }
    s = nbt_field(&p, "platform");
    const char *also = platform::unit().alsoPlatform;
    const bool foreign = s && also && !strcmp(s, also);
    if (!s || (!foreign && strcmp(s, platform::unit().platform))) {
        return core::Result<nbt_package>::failure(
            failure(platform::unitOf(s) ? "this application " NBT_OTHER_UNIT : "invalid manifest"));
    }
    s = nbt_field(&p, "compat");
    if (!nbt_token_valid(s, NBT_ID_MAX, NBT_TOKEN_DOT)) {
        return core::Result<nbt_package>::failure(failure("invalid manifest"));
    }
    memcpy(out.compatibility, s, strlen(s) + 1);
    s = nbt_field(&p, "size");
    if (!s || nbt_parse_u64(s, &out.payload_size, 0) || out.payload_size < 52 ||
        out.payload_size > NBT_PAYLOAD_MAX ||
        (head.format == 1 && out.payload_size != head.storedSize)) {
        return core::Result<nbt_package>::failure(failure("invalid manifest"));
    }
    s = nbt_field(&p, "sha256");
    if (!s || nbt_hex_decode(s, out.payload_hash, 32)) {
        return core::Result<nbt_package>::failure(failure("invalid manifest"));
    }
    if (head.format == 1) {
        memcpy(out.stored_hash, out.payload_hash, sizeof(out.stored_hash));
    } else { // NBTMGR2: the zstd bytes in the file, checked before they are decompressed
        uint64_t stored = 0;
        s = nbt_field(&p, "stored_size");
        if (!s || nbt_parse_u64(s, &stored, 0) || stored != head.storedSize) {
            return core::Result<nbt_package>::failure(failure("invalid manifest"));
        }
        s = nbt_field(&p, "stored_sha256");
        if (!s || nbt_hex_decode(s, out.stored_hash, 32)) {
            return core::Result<nbt_package>::failure(failure("invalid manifest"));
        }
    }
    out.executable_stored = head.storedSize;
    if (head.format == 2 && nextIs(p, "executable_stored") && !parseAssets(&p, &out)) {
        return core::Result<nbt_package>::failure(failure("invalid manifest"));
    }
    if (nbt_bridge_requirement_parse(&p, "", &out.bridge)) {
        return core::Result<nbt_package>::failure(failure("invalid manifest"));
    }
    if (foreign && !nbt_bridge_cap_has(out.bridge.uses, "runner")) {
        return core::Result<nbt_package>::failure(failure("this application " NBT_OTHER_UNIT));
    }
    while (*p && nextIs(p, "setting")) {
        s = nbt_field(&p, "setting");
        if (!s || nbt_settings_add(&out.settings, s)) {
            return core::Result<nbt_package>::failure(failure("invalid manifest"));
        }
    }
    while (*p && nextIs(p, "property")) {
        s = nbt_field(&p, "property");
        if (!s || out.properties == NBT_PACKAGE_PROPERTIES_MAX || !propertyValid(s)) {
            return core::Result<nbt_package>::failure(failure("invalid manifest"));
        }
        ++out.properties;
    }
    while (*p) {
        s = nbt_field(&p, "text");
        if (!s || out.text_lines == NBT_PACKAGE_TEXT_LINES_MAX || !textValid(s)) {
            return core::Result<nbt_package>::failure(failure("invalid manifest"));
        }
        ++out.text_lines;
    }
    return core::Result<nbt_package>::success(out);
}

} // namespace package
} // namespace nbt
