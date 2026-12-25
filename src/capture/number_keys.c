// SPDX-License-Identifier: MPL-2.0
#include "nbt/capture/number_keys.h"

#include "nbt/capture/control.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define KEYS_MAGIC "NBTKEYS1 "
#define KEYS_MAX 20u /* the magic, ten digits, the line's end */

int32_t nbt_number_keys_parse(const char *text, size_t size) {
    const size_t magic = sizeof(KEYS_MAGIC) - 1u;
    uint32_t pid = 0;
    size_t i;
    if (!text || size < magic + 2u || size > KEYS_MAX || memcmp(text, KEYS_MAGIC, magic) != 0 ||
        text[magic] == '0' || text[size - 1u] != '\n') {
        return -1;
    }
    for (i = magic; i + 1u < size; ++i) {
        const uint32_t digit = (uint32_t)(text[i] - '0');
        if (text[i] < '0' || text[i] > '9' || pid > (0x7fffffffu - digit) / 10u) {
            return -1;
        }
        pid = pid * 10u + digit;
    }
    return (int32_t)pid;
}

int32_t nbt_number_keys_read(const char *path) {
    char text[KEYS_MAX + 1u];
    size_t used = 0;
    const int fd = nbt_capture_open_shmem_checked(path, 0);
    if (fd < 0) {
        return -1;
    }
    while (used < sizeof(text)) {
        const ssize_t n = read(fd, text + used, sizeof(text) - used);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        used += (size_t)n;
    }
    close(fd);
    return nbt_number_keys_parse(text, used);
}

int nbt_number_keys_write(const char *path, int32_t pid) {
    char text[KEYS_MAX + 1u];
    const int n = pid > 0 ? snprintf(text, sizeof(text), KEYS_MAGIC "%ld\n", (long)pid) : -1;
    ssize_t put;
    int fd, ok;
    if (n <= 0 || (size_t)n >= sizeof(text)) {
        return -1;
    }
    fd = nbt_capture_open_shmem_checked(path, 1);
    if (fd < 0) {
        return -1;
    }
    do {
        put = write(fd, text, (size_t)n);
    } while (put < 0 && errno == EINTR);
    ok = put == n && ftruncate(fd, (off_t)n) == 0;
    return close(fd) == 0 && ok ? 0 : -1;
}

void nbt_number_keys_remove(const char *path, int32_t pid) {
    if (nbt_number_keys_read(path) == pid) {
        (void)unlink(path);
    }
}

int nbt_number_keys_step(nbt_number_keys_owner *owner, int down, int handed) {
    nbt_number_keys_owner now = *owner;
    if (now == NBT_NUMBER_KEYS_UP) {
        now = handed ? NBT_NUMBER_KEYS_IDRIVE : NBT_NUMBER_KEYS_APP;
    }
    *owner = down ? now : NBT_NUMBER_KEYS_UP; /* the release still goes where the press went */
    return now == NBT_NUMBER_KEYS_IDRIVE;
}
