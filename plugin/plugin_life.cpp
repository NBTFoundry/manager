// SPDX-License-Identifier: MPL-2.0
#include "plugin_life.hpp"

#include "launcher_spawn.hpp"
#include "nbt/storage/unit_storage.hpp"

#include <errno.h>
#include <stddef.h>
#include <unistd.h>

namespace nbt {
namespace plugin {
namespace {
const unsigned kFinishMs = 500;
volatile int working = 0, finalizing = 0;
bool allowed = true;
uint64_t provenAt = 0; // 0: proven
} // namespace

void lifeBegin() {
    finalizing = 0;
    allowed = storage::pluginStartAllowed();
}

bool lifeOpen(uint64_t now) {
    if (!allowed) {
        logError("this start goes without NBT Manager: iDrive ended after the last ones", 0);
        return false;
    }
    provenAt = now + storage::kStartProvenMs;
    const char *problem = storage::openUnitStorage();
    if (problem) { // no program starts, and iDrive runs on
        logError(problem, errno);
    }
    return true;
}

void lifePoll(uint64_t now) {
    if (provenAt && now >= provenAt) {
        provenAt = 0;
        storage::pluginStartProven();
    }
}

void lifeFinish() {
    (void)__sync_add_and_fetch(&finalizing, 1);
    for (unsigned ms = 0; ms < kFinishMs && __sync_add_and_fetch(&working, 0); ms += 5) {
        (void)usleep(5000);
    }
    if (allowed) {
        storage::pluginStartProven(); // iDrive stops by itself
    }
}

Working::Working() {
    (void)__sync_add_and_fetch(&working, 1);
}

Working::~Working() {
    (void)__sync_sub_and_fetch(&working, 1);
}

bool Working::stopped() const {
    return __sync_add_and_fetch(&finalizing, 0) != 0;
}

} // namespace plugin
} // namespace nbt
