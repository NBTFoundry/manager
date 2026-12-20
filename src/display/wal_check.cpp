// SPDX-License-Identifier: MPL-2.0
/* The launcher's --screen-check (nbt/display/screen_check.hpp): what the phone hears at once
 * when a camera or a video is on the original NBT's screen, instead of after the opening wait. */
#include "nbt/display/screen_check.hpp"

#include "wal_layer.hpp"

#if NBT_WAL_DISPLAY

namespace nbt {
namespace display {

int screenCheckMain(FILE *out) {
    wal::Table table;
    char why[160] = "";
    if (!wal::readTable(table, why, sizeof(why))) {
        fprintf(out, "SCREEN unknown %s\n", why);
        return 2;
    }
    const unsigned videos[] = {wal::kEarlyVideo, wal::kVideo, wal::kVideoRear};
    for (unsigned i = 0; i < sizeof(videos) / sizeof(videos[0]); ++i) {
        const wal::Window *video = table.find(videos[i]);
        if (video && video->visible) {
            fprintf(out, "SCREEN busy 0x%x\n", video->id);
            return 1;
        }
    }
    long z = 0, behind = 0;
    if (!wal::position(table, z, behind).ok()) {
        fprintf(out, "SCREEN busy 0x0\n");
        return 1;
    }
    fprintf(out, "SCREEN free\n");
    return 0;
}

} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY
