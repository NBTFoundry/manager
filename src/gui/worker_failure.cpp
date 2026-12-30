// SPDX-License-Identifier: MPL-2.0
/* What closed the GUI's channel to the worker, named for the crash report. */
#include "nbt/gui/worker_channel.hpp"

#include <errno.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {

void WorkerChannel::refuse(const char *command) {
    {
        core::LockGuard guard(mutex_);
        note(command, "unread");
    }
    stop();
}

const char *WorkerChannel::failure() const {
    core::LockGuard guard(mutex_);
    return failure_[0] ? failure_ : NULL; // written once: safe to read without the lock
}

void WorkerChannel::note(const char *command, const char *why) {
    if (!failure_[0]) {
        // The first word only: what follows can be a name or an address.
        const size_t word = strcspn(command, " ");
        snprintf(failure_, sizeof(failure_), "%.*s.%s", static_cast<int>(word < 9 ? word : 9),
                 command, why);
    }
}

void WorkerChannel::note(const char *command, int code) {
    char number[8];
    switch (code) {
    case ETIMEDOUT:
        note(command, "timeout");
        break;
    case EPIPE:
    case ECONNRESET:
        note(command, "ended");
        break;
    case EPROTO:
    case EMSGSIZE:
        note(command, "garbled");
        break;
    default:
        snprintf(number, sizeof(number), "err%d", code > 0 && code <= 9999 ? code : 0);
        note(command, number);
        break;
    }
}

} // namespace gui
} // namespace nbt
