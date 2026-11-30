// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_SELF_TEST_ROWS_HPP
#define NBT_WORKER_SELF_TEST_ROWS_HPP

/* The rows of a self test report while the worker gathers it
 * (docs/self-test.md), and the checks the worker makes itself. */

#include "nbt/bundled.h"
#include "nbt/fs.h"
#include "nbt/worker/self_test.hpp"

#include <stddef.h>

namespace nbt {
namespace worker {

struct SelfTestRows {
    enum { kMax = 64, kDetailMax = 40 };
    struct Entry {
        char key[24]; // <group>.<check>
        char result;  // p, f or s
        char detail[kDetailMax + 1];
    };
    /* A row more; the detail is cut to kDetailMax printable characters without
     * '|'. Nothing once kMax rows are there. */
    void add(const char *group, const char *check, char result, const char *detail);
    Entry entries[kMax];
    size_t count;
};

/* `manager.*`: the release, the runner, the files root, free space, how the
 * sound went since `prepared`, and the plugin as the installer sees it. */
void selfTestManagerChecks(nbt_fs *fs, const SelfTestPrepared &prepared, SelfTestRows &rows);
/* `<form>.crash` for a bundled application that ran: the guest's crash report
 * must be there, the other forms must have none. */
void selfTestCrashCheck(nbt_fs *fs, const nbt_bundled_app &bundled, SelfTestRows &rows);

} // namespace worker
} // namespace nbt

#endif
