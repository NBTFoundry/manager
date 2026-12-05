// SPDX-License-Identifier: MPL-2.0
#include "nbt/package/tar_header.hpp"
#include "nbt/fs.h"
#include "nbt/package.h"
#include <string.h>
namespace nbt {
namespace package {
namespace {
// ustar header fields (POSIX pax "ustar Interchange Format").
const size_t kName = 0, kNameSize = 100, kMode = 100, kSize = 124, kChecksum = 148, kType = 156,
             kLink = 157, kMagic = 257, kPrefix = 345, kPrefixSize = 155;

bool nameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
           c == '_' || c == '-' || c == '+';
}

// 1-8 names of 1-64 name characters, joined by '/', none starting with '.'.
bool validPath(const char *path) {
    const size_t length = strlen(path);
    unsigned parts = 0;
    if (!length || length > NBT_ASSET_PATH_MAX) {
        return false;
    }
    for (const char *part = path;; ++part) {
        const char *end = strchr(part, '/');
        const size_t n = end ? static_cast<size_t>(end - part) : strlen(part);
        if (!n || n > NBT_ASSET_NAME_MAX || part[0] == '.' || ++parts > NBT_ASSET_DEPTH_MAX) {
            return false;
        }
        for (size_t i = 0; i < n; ++i) {
            if (!nameChar(part[i])) {
                return false;
            }
        }
        if (!end) {
            return true;
        }
        part = end;
    }
}

// An octal number field: optional leading spaces, 1+ digits, then only NULs
// or spaces. Base-256 and values above 2^40 are refused.
bool octal(const unsigned char *field, size_t size, uint64_t *out) {
    size_t i = 0;
    uint64_t value = 0;
    while (i < size && field[i] == ' ') {
        ++i;
    }
    const size_t first = i;
    for (; i < size && field[i] >= '0' && field[i] <= '7'; ++i) {
        value = value * 8 + (field[i] - '0');
        if (value > (1ull << 40)) {
            return false;
        }
    }
    if (i == first) {
        return false;
    }
    for (; i < size; ++i) {
        if (field[i] && field[i] != ' ') {
            return false;
        }
    }
    *out = value;
    return true;
}

// A name field: up to its size, or to its first NUL with only NULs after it.
bool text(const unsigned char *field, size_t size, size_t *length) {
    size_t n = 0;
    while (n < size && field[n]) {
        ++n;
    }
    for (size_t i = n; i < size; ++i) {
        if (field[i]) {
            return false;
        }
    }
    *length = n;
    return true;
}

bool zeros(const unsigned char *data, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (data[i]) {
            return false;
        }
    }
    return true;
}

} // namespace
bool tarHeader(const unsigned char (&block)[512], TarEntry &entry) {
    unsigned sum = 0;
    for (size_t i = 0; i < sizeof(block); ++i) {
        sum += i >= kChecksum && i < kChecksum + 8 ? ' ' : block[i];
    }
    uint64_t checksum = 0, size = 0, mode = 0;
    const unsigned char type = block[kType];
    size_t prefix = 0, name = 0, link = 0;
    if (!octal(block + kChecksum, 8, &checksum) || checksum != sum ||
        memcmp(block + kMagic,
               "ustar\0"
               "00",
               8) ||
        !octal(block + kSize, 12, &size) || !octal(block + kMode, 8, &mode) ||
        (type != '0' && type != 0 && type != '5') || (type == '5' && size) ||
        size > NBT_ASSETS_SIZE_MAX || !text(block + kName, kNameSize, &name) ||
        !text(block + kPrefix, kPrefixSize, &prefix) || !text(block + kLink, 100, &link) || link) {
        return false;
    }
    size_t length = 0;
    if (prefix + 1 + name >= sizeof(entry.path)) {
        return false;
    }
    if (prefix) {
        memcpy(entry.path, block + kPrefix, prefix);
        entry.path[prefix] = '/';
        length = prefix + 1;
    }
    memcpy(entry.path + length, block + kName, name);
    length += name;
    if (type == '5' && length && entry.path[length - 1] == '/') {
        --length;
    }
    entry.path[length] = 0;
    entry.folder = type == '5';
    entry.executable = (mode & 0100) != 0;
    entry.size = size;
    return validPath(entry.path);
}
bool tarZeros(const unsigned char *data, size_t count) {
    return zeros(data, count);
}
} // namespace package
} // namespace nbt
