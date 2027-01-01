// SPDX-License-Identifier: MPL-2.0
#include "nbt/launcher/slot_select.hpp"
#include "nbt/manager_stage.h"
#include "nbt/platform/unit.hpp"
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    nbt_fs fs;
    char error[160];
    int initial, recovery, upload;
    unsigned char digest[32], bytes[8192];
    SHA256_CTX sha;
    ssize_t count;
    if (!nbt::platform::selectUnitFromEnvironment() || argc != 3 ||
        nbt_fs_init(&fs, argv[1], error, sizeof(error))) {
        return 2;
    }
    if (!strcmp(argv[2], "requested")) { /* the launcher's step at an opening */
        const int staged = nbt_manager_stage_requested(&fs);
        printf("%d\n", staged);
        return staged < 0 ? 1 : 0;
    }
    if (!strcmp(argv[2], "select") || !strcmp(argv[2], "select-all")) {
        /* The launcher's two steps after an approval: the known-good slot is damaged in
         * between, which only a second look at it (select-all) sees. */
        nbt::storage::ManagedRoot root(fs);
        nbt::launcher::SlotStore store(root);
        nbt_manager_state state;
        nbt_manager_slot checked;
        bool trial = false;
        if (nbt_manager_stage_requested(&fs, &checked) != 1) {
            return 1;
        }
        const char slot[2] = {(char)('0' + checked.slot), 0};
        if (nbt_fs_unlink(&fs, NBT_FS_MANAGER_SLOT_GUI, "manager", slot)) {
            return 2;
        }
        const bool all = !strcmp(argv[2], "select-all");
        const bool ok =
            nbt::launcher::selectSlot(root, store, state, trial, all ? NULL : &checked).ok();
        printf("%d %d %llu\n", ok, trial, (unsigned long long)state.active.sequence);
        return 0;
    }
    initial = !strcmp(argv[2], "initial");
    recovery = !strcmp(argv[2], "recovery");
    if (!initial && !recovery && strcmp(argv[2], "update")) {
        return 2;
    }
    upload = nbt_fs_open(&fs, NBT_FS_MANAGER_UPLOAD, "manager", NULL, NBT_FS_READ);
    if (upload < 0) {
        return 2;
    }
    SHA256_Init(&sha);
    while ((count = read(upload, bytes, sizeof(bytes))) > 0) {
        SHA256_Update(&sha, bytes, (size_t)count);
    }
    if (count < 0 || close(upload)) {
        return 2;
    }
    SHA256_Final(digest, &sha);
    if (nbt_manager_stage(&fs, initial, recovery, digest, error, sizeof(error))) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }
    if (*error) {
        fprintf(stderr, "%s\n", error);
    }
    return 0;
}
