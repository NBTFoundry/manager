// SPDX-License-Identifier: MPL-2.0
#include "nbt/autostart.h"
#include "nbt/util.h"
#include "nbt/worker/ipc_dispatcher.hpp"
#include <string.h>
namespace nbt {
namespace worker {
core::Status IpcDispatcher::handleStart(char *cursor, uint64_t nowMs) {
    char *app = cursor;
    if (!app || strchr(app, ' ')) {
        return control_.respond("ERR invalid-command\n");
    }
    if (!nbt_token_valid(app, NBT_ID_MAX, 0) || !strcmp(app, "manager") ||
        nbt_fs_exists(root_.legacy(), NBT_FS_PROFILE, app, NULL) != 1) {
        return control_.respond("ERR start\n");
    }
    if ((worker_.state().updateLock.valid() && !strcmp(app, worker_.state().app)) ||
        nbt_autostart_clear(root_.legacy(), app)) {
        return control_.respond("ERR settings\n");
    }
    // USB goes to an accessory application's host in Worker's host-start hook.
    core::Result<StartResult> result = worker_.start(app, nowMs);
    if (!result.get()) {
        return control_.respond("ERR start\n");
    }
    // In StartResult's order.
    static const char *const kReplies[] = {
        "OK\n",          "ERR running\n",     "OK screen\n",
        "ERR screen\n",  "ERR quarantined\n", "ERR incompatible\n",
        "ERR usb-busy\n"};
    return control_.respond(kReplies[static_cast<int>(result.value())]);
}

} // namespace worker
} // namespace nbt
