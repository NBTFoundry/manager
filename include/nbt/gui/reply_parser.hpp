// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_REPLY_PARSER_HPP
#define NBT_GUI_REPLY_PARSER_HPP

#include "nbt/gui/ui_controller.hpp"

namespace nbt {
namespace gui {

class ReplyParser {
public:
    static bool isError(const char *reply);
    static bool samePackage(const WorkerStatus &a, const WorkerStatus &b);
    static int parseStatus(const char *reply, WorkerStatus &status);
    static int parseApps(UiController &ui, const char *reply);
    /* RUNNING. An application the last LIST lacks is left out, not an error: the
     * self test's (bundled), or one installed since, which sets ui.listStale so
     * the list is read again (crash-intake #36: Open on an install's result, the
     * GUI ended as the new application ran). Same for SERVICES, without the flag. */
    static int parseRunning(UiController &ui, const char *reply);
    /* SERVICES: the applications whose service runs (docs/service-bridge.md). */
    static int parseServices(UiController &ui, const char *reply);
    /* SETTINGS (settings_reply.cpp). */
    static int parseSettings(UiController &ui, const char *reply);
    static int parseSession(UiController &ui, const char *reply);
    /* BATCH: a phone's "Update all" batch, into ui.batch. */
    static int parseBatch(UiController &ui, const char *reply);
    /* PROGRESS\t<step>\t<percent>: the install's step (NBT_STEP_*) and its percentage. */
    static int parseProgress(const char *reply, unsigned &step, unsigned &percent);
    /* `reply`'s tab-separated fields, exactly `want` of them, in `copy`
     * (kReplyMax bytes): 0, else -1 (a control character, another count). */
    static int split(char *copy, const char *reply, char **fields, size_t want);
};

} // namespace gui
} // namespace nbt

#endif
