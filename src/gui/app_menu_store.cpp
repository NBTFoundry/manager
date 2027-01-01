// SPDX-License-Identifier: MPL-2.0
/* manager/app-menu: icons or a list, and the applications in the driver's order. Read before
 * the first frame, written on the file thread (file_work.hpp). */
#include "nbt/gui/app_hint.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/app_menu.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/log.h"
#include "nbt/storage/durable_text.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <new>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace gui {
namespace {

const size_t kRecordSize = 6 + kAppsMax * (kIdMax + 1);

char *line(char *&next) {
    char *value = next;
    char *end = strchr(value, '\n');
    if (!end) {
        return NULL;
    }
    *end = 0;
    next = end + 1;
    return value;
}

struct SaveJob : FileJob {
    void run() {
        status = storage::DurableText::replace(*root, NBT_FS_MANAGER_APP_MENU_NEXT,
                                               NBT_FS_MANAGER_APP_MENU, "manager",
                                               core::Span<const char>(record, used));
    }
    std::shared_ptr<storage::ManagedRoot> root;
    char record[kRecordSize];
    size_t used = 0;
    core::Status status;
};

} // namespace

void AppMenu::start(const char *root) {
    appIconsStart(root);
    enabled_ = icons_ = true;
    custom_ = false;
    savedCount_ = 0;
    pickedFrom_ = kAppsMax;
    persistent_ = root != NULL;
    hint_ = true;
    unnamed_ = false;
    saving_.reset();
    (void)fileFinish(5000); // what another menu of this process wrote: none but in tests
    root_.reset(new (std::nothrow) storage::ManagedRoot());
    if (!root || !root_ || !root_->initialize(root).ok()) {
        return;
    }
    hint_ = appHintDue(root_);
    auto file = root_->open(NBT_FS_MANAGER_APP_MENU, "manager", NULL, NBT_FS_READ);
    if (!file.get()) {
        return;
    }
    char record[kRecordSize + 1];
    size_t used = 0;
    while (used < sizeof(record)) {
        const ssize_t n = read(file.value().get(), record + used, sizeof(record) - used);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            return;
        }
        if (!n) {
            break;
        }
        used += static_cast<size_t>(n);
    }
    if (!used || used > kRecordSize || memchr(record, 0, used)) {
        return;
    }
    record[used] = 0;
    char *next = record;
    const char *mode = line(next);
    if (!mode || (strcmp(mode, "icons") && strcmp(mode, "list"))) {
        return;
    }
    size_t count = 0;
    while (*next) {
        const char *id = line(next);
        if (!id || !nbt_token_valid(id, kIdMax, 0) || count == kAppsMax) {
            return;
        }
        for (size_t i = 0; i < count; ++i) {
            if (!strcmp(ids_[i], id)) {
                return;
            }
        }
        strcpy(ids_[count++], id);
    }
    icons_ = !strcmp(mode, "icons");
    savedCount_ = count;
    custom_ = count != 0;
}

bool AppMenu::save() {
    if (!persistent_) {
        return true;
    }
    SaveJob *job = root_ ? new (std::nothrow) SaveJob() : NULL;
    if (!job) {
        return false;
    }
    saving_.reset(job);
    job->root = root_;
    const char *mode = icons_ ? "icons\n" : "list\n";
    size_t used = strlen(mode);
    memcpy(job->record, mode, used);
    for (size_t i = 0; i < savedCount_; ++i) {
        const size_t len = strlen(ids_[i]);
        memcpy(job->record + used, ids_[i], len);
        used += len;
        job->record[used++] = '\n';
    }
    job->used = used;
    filePost(saving_);
    (void)fileWait(saving_);
    return !saveFailed();
}

bool AppMenu::saveFailed() {
    if (!fileDone(saving_)) {
        return false;
    }
    const core::Status status = static_cast<const SaveJob &>(*saving_).status;
    saving_.reset();
    if (!status.ok()) {
        nbt_logf("app menu: cannot save preferences (errno %d)", status.code());
    }
    return !status.ok();
}

} // namespace gui
} // namespace nbt
