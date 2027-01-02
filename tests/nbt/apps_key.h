// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TESTS_APPS_KEY_H
#define NBT_TESTS_APPS_KEY_H

/* The apps key as a file, for the test programs that hand one on: the manager itself reads it
 * into memory (include/nbt/apps_key.hpp). */
#include <fcntl.h>
#include <stdlib.h>

static inline int nbt_apps_key_fd(void) {
    const char *path = getenv("NBT_TEST_APPS_KEY");
    return path ? open(path, O_RDONLY) : -1;
}

#endif
