// SPDX-License-Identifier: MPL-2.0
#include "nbt/launcher/manager_crash.hpp"

#include "nbt/gui/gui_stage.hpp"
#include "nbt/log/crash_report.hpp"
#include "nbt/process.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace launcher {
namespace {

/* Up to `size` bytes of `kind`: its first, or with `newest` its last. */
size_t readManagerFile(const storage::ManagedRoot &root, nbt_fs_path_kind kind, char *out,
                       size_t size, bool newest) {
    core::Result<core::UniqueFd> opened = root.open(kind, "manager", NULL, NBT_FS_READ);
    if (!opened.ok()) {
        return 0;
    }
    core::UniqueFd fd(opened.value().release());
    struct stat st;
    if (newest && !fstat(fd.get(), &st) && st.st_size > static_cast<off_t>(size) &&
        lseek(fd.get(), st.st_size - static_cast<off_t>(size), SEEK_SET) < 0) {
        return 0;
    }
    size_t used = 0;
    while (used < size) {
        const ssize_t count = read(fd.get(), out + used, size - used);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            break;
        }
        used += static_cast<size_t>(count);
    }
    return used;
}

void logCrashMarker(const char *record, size_t used) {
    if (!used) {
        return;
    }
    fprintf(stderr, "nbt-manager-launcher: %.*s", static_cast<int>(used), record);
    if (record[used - 1] != '\n') {
        fputc('\n', stderr);
    }
}

const char *faultName(int guiFault) {
    switch (guiFault) {
    case NBT_PROCESS_FAULT_NOT_READY:
        return "not-ready";
    case NBT_PROCESS_FAULT_HEARTBEAT:
        return "heartbeat";
    case NBT_PROCESS_FAULT_PROTOCOL:
        return "protocol";
    case NBT_PROCESS_FAULT_RELEASED:
        return "lease";
    default:
        return NULL;
    }
}

} // namespace

void reportManagerCrash(storage::ManagedRoot &root, const nbt_manager_state &state,
                        const char *reason, pid_t guiPid, int guiFault) {
    char record[512];
    size_t recordSize =
        readManagerFile(root, NBT_FS_MANAGER_CRASH, record, sizeof(record) - 1, false);
    logCrashMarker(record, recordSize);
    char stage[gui::kGuiStageMax + 1];
    const nbt_fs *legacyRoot = root.legacy();
    const bool hasStage = guiPid > 0 && legacyRoot &&
                          gui::guiStageRead(legacyRoot->root, guiPid, stage, sizeof(stage));
    const char *fault = faultName(guiFault);
    char stageLine[128];
    size_t stageLen = 0;
    if (hasStage && fault) {
        const int n =
            snprintf(stageLine, sizeof(stageLine), "[manager] stage: %s (%s)\n", stage, fault);
        stageLen =
            (n > 0 && static_cast<size_t>(n) < sizeof(stageLine)) ? static_cast<size_t>(n) : 0;
    } else if (hasStage) {
        const int n = snprintf(stageLine, sizeof(stageLine), "[manager] stage: %s\n", stage);
        stageLen =
            (n > 0 && static_cast<size_t>(n) < sizeof(stageLine)) ? static_cast<size_t>(n) : 0;
    } else if (fault) {
        const int n =
            snprintf(stageLine, sizeof(stageLine), "[manager] stage: unknown (%s)\n", fault);
        stageLen =
            (n > 0 && static_cast<size_t>(n) < sizeof(stageLine)) ? static_cast<size_t>(n) : 0;
    }
    logCrashMarker(stageLine, stageLen);
    static const size_t kDebugTail = 16 * 1024;
    char *debug = static_cast<char *>(malloc(kDebugTail));
    const size_t debugSize =
        debug ? readManagerFile(root, NBT_FS_MANAGER_LOG, debug, kDebugTail, true) : 0;
    char version[49];
    log::sequenceVersion(state.active.sequence, version, sizeof(version));
    const log::CrashFacts facts = {"manager",  version, state.active.sequence, NULL, 0,
                                   UINT64_MAX, reason};
    log::CrashSection sections[2];
    size_t count = 0;
    if (recordSize || stageLen) {
        log::CrashSection marker = {"The GUI's crash record", {NULL, NULL}, {0, 0}};
        size_t slot = 0;
        if (recordSize) {
            if (stageLen && record[recordSize - 1] != '\n') {
                record[recordSize++] = '\n';
            }
            marker.data[slot] = record;
            marker.size[slot++] = recordSize;
        }
        if (stageLen) {
            marker.data[slot] = stageLine;
            marker.size[slot++] = stageLen;
        }
        sections[count++] = marker;
    }
    if (debugSize) {
        const log::CrashSection tail = {
            "NBT Manager's debug log, its newest 16 KiB", {debug, NULL}, {debugSize, 0}};
        sections[count++] = tail;
    }
    (void)log::writeCrashReport(root.legacy(), facts, sections, count, NULL);
    free(debug);
}

} // namespace launcher
} // namespace nbt
