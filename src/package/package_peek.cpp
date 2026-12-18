// SPDX-License-Identifier: MPL-2.0
/* What a package still arriving says it is: the first lines of its manifest,
 * which follows the header (nbt/package.h). Nothing here is checked against a
 * signature. */
#include "nbt/package.h"

#include "nbt/package/manifest_scanner.hpp"
#include "nbt/package/package_manifest.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

namespace {

/* `size` bytes at `offset`, all of them or false. */
bool readAt(int fd, void *out, size_t size, off_t offset) {
    size_t done = 0;
    while (done < size) {
        const ssize_t n = pread(fd, static_cast<char *>(out) + done, size - done,
                                offset + static_cast<off_t>(done));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}

} // namespace

int nbt_package_peek_arriving(int fd, char app[NBT_ID_MAX + 1], char version[NBT_VERSION_MAX + 1]) {
    using namespace nbt::package;
    unsigned char header[kPackageHeaderSize];
    // "app=", "package=" and "version=" with their longest values, and a line more.
    char text[4 + NBT_ID_MAX + 8 + 32 + 8 + NBT_VERSION_MAX + 3 + 16];
    if (!app || !version || !readAt(fd, header, sizeof(header), 0) || header[7] != '\n' ||
        header[6] < '1' || header[6] > '9') {
        return -1;
    }
    if (!memcmp(header, "NBTRLS", 6)) { // an NBT Manager release: its version is further in
        strcpy(app, "manager");
        version[0] = 0;
        return 0;
    }
    const uint32_t manifest = PackageStream::be32(header + 8);
    if (memcmp(header, "NBTMGR", 6) || !manifest || manifest > NBT_MANIFEST_MAX) {
        return -1;
    }
    const size_t size = manifest < sizeof(text) - 1 ? manifest : sizeof(text) - 1;
    if (!readAt(fd, text, size, kPackageHeaderSize) || memchr(text, 0, size)) {
        return -1;
    }
    text[size] = 0;
    char *p = text;
    const char *id = nbt_field(&p, "app");
    const char *package = nbt_field(&p, "package");
    const char *number = nbt_field(&p, "version");
    // A package never is the manager's own: that one comes as a release.
    if (!package || !nbt_token_valid(id, NBT_ID_MAX, 0) || !strcmp(id, "manager") ||
        !nbt_token_valid(number, NBT_VERSION_MAX, NBT_TOKEN_UPPER | NBT_TOKEN_DOT)) {
        return -1;
    }
    strcpy(app, id);
    strcpy(version, number);
    return 0;
}
