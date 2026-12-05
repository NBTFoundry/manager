// SPDX-License-Identifier: MPL-2.0
#include "nbt/core/unique_fd.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/storage/presentation.hpp"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    if (argc != 4) {
        return 2;
    }
    nbt_fs fs;
    char error[256];
    nbt::core::UniqueFd package(open(argv[1], O_RDONLY)), key(open(argv[2], O_RDONLY));
    nbt_package verified;
    if (nbt_fs_init(&fs, argv[3], error, sizeof(error)) ||
        nbt_package_verify(package.get(), key.get(), "test", "demo-1", &verified, error,
                           sizeof(error))) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }
    if (!nbt::storage::savePresentation(&fs, package.get(), verified)) {
        return 3;
    }
    nbt::package::Presentation out;
    if (!nbt::storage::loadPresentation(&fs, verified.package_hash, out)) {
        return 4;
    }
    printf("%s %zu\n", out.name, out.icon.size());
    unsigned char wrong[32];
    memcpy(wrong, verified.package_hash, 32);
    wrong[0] ^= 1;
    if (nbt::storage::loadPresentation(&fs, wrong, out)) {
        return 5;
    }
    return 0;
}
