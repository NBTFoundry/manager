// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_MAPPED_CHANNELS_HPP
#define NBT_PROCESS_MAPPED_CHANNELS_HPP
#include "nbt/core/unique_fd.hpp"
namespace nbt {
namespace process {
/* Private copies survive spawn's descriptor mapping; all paths close them. */
class MappedChannels {
public:
    MappedChannels(int status, int most, int gamepad, int controller, int output, int hold = -1,
                   int diag = -1, int companion = -1, int touch = -1, int mic = -1, int someip = -1,
                   int dsi = -1, int accessory = -1, int wifi = -1, int spp = -1, int tap = -1,
                   int capture = -1, int hud = -1);
    bool valid() const {
        return valid_;
    }
    int status() const {
        return fds_[0].get();
    }
    int most() const {
        return fds_[1].get();
    }
    int gamepad() const {
        return fds_[2].get();
    }
    int controller() const {
        return fds_[3].get();
    }
    int output() const {
        return fds_[4].get();
    }
    int hold() const {
        return fds_[5].get();
    }
    int diag() const {
        return fds_[6].get();
    }
    int companion() const {
        return fds_[7].get();
    }

    int touch() const {
        return fds_[8].get();
    }
    int mic() const {
        return fds_[9].get();
    }
    int someip() const {
        return fds_[10].get();
    }
    int dsi() const {
        return fds_[11].get();
    }
    int accessory() const {
        return fds_[12].get();
    }
    int wifi() const {
        return fds_[13].get();
    }
    int spp() const {
        return fds_[14].get();
    }
    int tap() const {
        return fds_[15].get();
    }
    int capture() const {
        return fds_[16].get();
    }

    int hud() const {
        return fds_[17].get();
    }

private:
    core::UniqueFd fds_[18];
    bool valid_;
};
} // namespace process
} // namespace nbt
#endif
