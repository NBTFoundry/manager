// SPDX-License-Identifier: MPL-2.0
/* The application on the panel when iDrive takes the screen (NAV, MENU,
 * OPTION, a call): the GUI asks its host to pause it (SIGUSR2). The host
 * stops it, continues it on the next show and stops it after 2 minutes
 * (nbt/process/app_pause.hpp). The plugin brings it back once what took the
 * screen has passed (nbt/gui/app_return.hpp): the GUI names it there. */
#include "nbt/app_host.h"
#include "nbt/display/layer_manager.hpp"
#include "nbt/fs.h"
#include "nbt/gui/app_return.hpp"
#include "nbt/gui/gui_session.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/log.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {

void GuiSession::pauseShownApp(bool toReturn) {
    if (!panel_.active(display::kAppSurface) || !ui_.target[0]) {
        return;
    }
    nbt_fs fs;
    char error[128];
    if (!config_.root || nbt_fs_init(&fs, config_.root, error, sizeof(error))) {
        nbt_logf("cannot pause %s: no managed root", ui_.target);
        return;
    }
    errno = 0;
    if (nbt_app_host_signal(&fs, ui_.target, SIGUSR2)) {
        nbt_logf("cannot pause %s (errno %d)", ui_.target, errno);
        return;
    }
    nbt_logf("%s paused while iDrive is shown; stopped after 2 minutes", ui_.target);
    if (!toReturn) {
        return;
    }
    ShortcutRecord record;
    memset(&record, 0, sizeof(record));
    record.ms = nowMs_;
    record.word = ShortcutStart;
    snprintf(record.app, sizeof(record.app), "%s", ui_.target);
    if (!shortcutRecordWrite(appReturnPath(), record)) {
        nbt_logf("cannot note %s to come back (errno %d)", ui_.target, errno);
    }
}

} // namespace gui
} // namespace nbt
