// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_hint.hpp"

#include "nbt/gui/file_work.hpp"
#include "nbt/storage/durable_text.hpp"

#include <errno.h>
#include <new>
#include <stdio.h>
#include <unistd.h>

namespace nbt {
namespace gui {
namespace {

struct CountJob : FileJob {
    void run() {
        char text[4];
        const int size = snprintf(text, sizeof(text), "%u\n", opens);
        (void)storage::DurableText::replace(
            *root, NBT_FS_MANAGER_APP_HINTS_NEXT, NBT_FS_MANAGER_APP_HINTS, "manager",
            core::Span<const char>(text, static_cast<size_t>(size)));
    }
    std::shared_ptr<storage::ManagedRoot> root;
    unsigned opens = 0;
};

} // namespace

bool appHintDue(const std::shared_ptr<storage::ManagedRoot> &root) {
    unsigned opens = 0;
    auto file = root->open(NBT_FS_MANAGER_APP_HINTS, "manager", NULL, NBT_FS_READ);
    if (file.get()) {
        char digit = 0;
        ssize_t n;
        do {
            n = read(file.value().get(), &digit, 1);
        } while (n < 0 && errno == EINTR);
        opens = n == 1 && digit >= '0' && digit <= '9' ? static_cast<unsigned>(digit - '0') : 0;
    }
    if (opens >= kHintOpens) {
        return false;
    }
    CountJob *job = new (std::nothrow) CountJob();
    if (job) {
        job->root = root;
        job->opens = opens + 1;
        const FileJobRef posted(job);
        filePost(posted);
        (void)fileWait(posted);
    }
    return true;
}

} // namespace gui
} // namespace nbt
