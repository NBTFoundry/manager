// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/mapped_channels.hpp"
#include <fcntl.h>
namespace nbt {
namespace process {
MappedChannels::MappedChannels(int status, int most, int gamepad, int controller, int output,
                               int hold, int diag, int companion, int touch, int mic, int someip,
                               int dsi, int accessory, int wifi, int spp, int tap, int capture,
                               int hud)
    : fds_(), valid_(true) {
    const int sources[] = {status,    most,      gamepad, controller, output,  hold,
                           diag,      companion, touch,   mic,        someip,  dsi,
                           accessory, wifi,      spp,     tap,        capture, hud};
    // Above every descriptor the child gets (0-21).
    for (unsigned i = 0; i < sizeof(sources) / sizeof(sources[0]); ++i) {
        if (sources[i] < 0) {
            continue;
        }
        fds_[i].reset(fcntl(sources[i], F_DUPFD, 22));
        if (!fds_[i].valid()) {
            valid_ = false;
            break;
        }
    }
}
} // namespace process
} // namespace nbt
