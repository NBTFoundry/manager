// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/phone_icon.hpp"
#include "nbt/transaction.h"
#include "nbt/util.h"
#include "nbt/worker/worker.hpp"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
namespace nbt {
namespace worker {
int phoneAppIcon(Worker &worker, const char *body, LogReply &reply) {
    char text[72];
    const size_t length = body ? strlen(body) : 0;
    if (!length || length >= sizeof(text) || body[length - 1] != '\n') {
        return 400;
    }
    memcpy(text, body, length - 1);
    text[length - 1] = 0;
    char *sequence = strchr(text, '\t');
    if (!sequence) {
        return 400;
    }
    *sequence++ = 0;
    if (!nbt_token_valid(text, 48, 0) || !strcmp(text, "manager")) {
        return 400;
    }
    if (worker.busy() && !strcmp(worker.state().app, text)) {
        return 409;
    }
    nbt_fs *fs = worker.root().legacy();
    nbt_installed installed;
    if (nbt_tx_installed(fs, text, &installed)) {
        return 404;
    }
    char expected[24];
    snprintf(expected, sizeof(expected), "%llu",
             static_cast<unsigned long long>(installed.sequence));
    if (strcmp(sequence, expected)) {
        return 409;
    }
    reply.reset();
    reply.files[0].reset(nbt_fs_open(fs, NBT_FS_APP_ICON, text, NULL, NBT_FS_READ));
    struct stat st;
    unsigned char header[29];
    static const unsigned char expectedHeader[] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0,
                                                   0,   13, 73, 72, 68, 82, 0,  0,  1, 0,
                                                   0,   0,  1,  0,  8,  6,  0,  0,  0};
    const int fd = reply.files[0].get();
    if (fd < 0 || fstat(fd, &st) || st.st_size < 57 || st.st_size > 128 * 1024 ||
        read(fd, header, sizeof(header)) != sizeof(header) ||
        memcmp(header, expectedHeader, sizeof(header)) || lseek(fd, 0, SEEK_SET) != 0) {
        reply.reset();
        return 404;
    }
    reply.sizes[0] = static_cast<uint64_t>(st.st_size);
    return 200;
}
} // namespace worker
} // namespace nbt
