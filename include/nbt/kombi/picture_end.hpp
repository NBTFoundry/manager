// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "nbt/gui/car_data_relay.hpp"
#include <stdint.h>
#include <unistd.h>

namespace nbt {
namespace kombi {
// A direct writer or the plugin can revoke an outstanding end even while
// the display process is restarting. Only the display process creates it.
inline void revokePicture(const char *dir) {
    char path[256];
    if (!gui::appRecordPath(dir, "display", "pipend", path, sizeof(path))) {
        (void)unlink(path);
    }
}

class PictureEnd {
public:
    PictureEnd(const char *dir, bool j29);
    bool remember(uint8_t target, uint32_t handle);
    bool current(bool refresh);
    void forget();
    uint8_t target() const {
        return target_;
    }
    uint32_t handle() const {
        return handle_;
    }

private:
    char path_[256] = {};
    uint8_t target_ = 0;
    uint32_t handle_ = 0;
    uint64_t stamp_ = 0;
};
} // namespace kombi
} // namespace nbt
