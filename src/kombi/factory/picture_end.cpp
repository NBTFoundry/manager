// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/picture_end.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/kombi/bytes.hpp"
#include "nbt/kombi/native.hpp"
#include <errno.h>

namespace nbt {
namespace kombi {
namespace {
// Fixed byte layout, including the controller returned on a cold G30.
// A live picture renews the record. A retry never extends its lifetime.
const uint64_t lifetime = 30000;
const unsigned length = 14;
bool fresh(uint64_t stamp, uint64_t now) {
    return stamp && stamp <= now && now - stamp <= lifetime;
}
uint64_t timestamp(const uint8_t *record) {
    return (uint64_t(get32(record + 6)) << 32) | get32(record + 10);
}
} // namespace

PictureEnd::PictureEnd(const char *dir, bool j29) {
    if (gui::appRecordPath(dir, "display", "pipend", path_, sizeof(path_))) {
        path_[0] = 0;
        return;
    }
    uint8_t buf[length + 1];
    const int n = gui::shmemReadLine(path_, reinterpret_cast<char *>(buf), sizeof(buf));
    if (n < 0 && errno == ENOENT) {
        return;
    }
    if (n != int(length) || buf[0] != 1 || !pipTarget(j29, buf[1]) || !get32(buf + 2) ||
        get32(buf + 2) == UINT32_MAX || (j29 && get32(buf + 2) != 200) ||
        !fresh(timestamp(buf), timeMs())) {
        forget();
        return;
    }
    target_ = buf[1];
    handle_ = get32(buf + 2);
    stamp_ = timestamp(buf);
}

bool PictureEnd::remember(uint8_t target, uint32_t handle) {
    const uint64_t now = timeMs();
    uint8_t buf[length] = {1, target};
    put32(buf + 2, handle);
    put32(buf + 6, uint32_t(now >> 32));
    put32(buf + 10, uint32_t(now));
    if (!now || !path_[0] ||
        gui::shmemWriteLine(path_, reinterpret_cast<const char *>(buf), sizeof(buf))) {
        forget();
        return false;
    }
    target_ = target;
    handle_ = handle;
    stamp_ = now;
    return true;
}

bool PictureEnd::current(bool refresh) {
    const uint64_t now = timeMs();
    uint8_t buf[length + 1];
    if (!target_ || !fresh(stamp_, now) ||
        gui::shmemReadLine(path_, reinterpret_cast<char *>(buf), sizeof(buf)) != int(length) ||
        buf[0] != 1 || buf[1] != target_ || get32(buf + 2) != handle_ || timestamp(buf) != stamp_) {
        return false;
    }
    return !refresh || now - stamp_ < 1000 || remember(target_, handle_);
}

void PictureEnd::forget() {
    if (path_[0] && unlink(path_) && errno != ENOENT) {
        // Do not open a new picture if its end cannot be removed.
        path_[0] = 0;
    }
    target_ = 0;
    handle_ = 0;
    stamp_ = 0;
}
} // namespace kombi
} // namespace nbt
