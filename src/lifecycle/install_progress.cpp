// SPDX-License-Identifier: MPL-2.0
#include "nbt/install_progress.h"

#include <pthread.h>

namespace {

pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
unsigned gStep = NBT_STEP_NONE;
uint64_t gDone = 0;
uint64_t gTotal = 0;

} // namespace

void nbt_install_step(unsigned step, uint64_t total) {
    pthread_mutex_lock(&gLock);
    gStep = step <= NBT_STEPS ? step : NBT_STEP_NONE;
    gDone = 0;
    gTotal = total;
    pthread_mutex_unlock(&gLock);
}

void nbt_install_step_done(uint64_t done) {
    pthread_mutex_lock(&gLock);
    gDone = done < gTotal ? done : gTotal;
    pthread_mutex_unlock(&gLock);
}

void nbt_install_progress(void *context, uint64_t done) {
    (void)context;
    nbt_install_step_done(done);
}

void nbt_install_step_read(unsigned *step, unsigned *percent) {
    pthread_mutex_lock(&gLock);
    const unsigned value = gTotal ? static_cast<unsigned>(gDone * 100u / gTotal) : 0u;
    if (step) {
        *step = gStep;
    }
    if (percent) {
        *percent = value;
    }
    pthread_mutex_unlock(&gLock);
}
