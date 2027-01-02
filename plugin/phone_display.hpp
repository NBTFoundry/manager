// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLUGIN_PHONE_DISPLAY_HPP
#define NBT_PLUGIN_PHONE_DISPLAY_HPP
#include <stddef.h>
#include <stdint.h>
namespace nbt {
namespace plugin {
// Trivial storage: no startup constructor or allocation in the HMI process.
/* Is iDrive's own surface (256) the only one shown on the panel's layer?
 * LayerManagerControl `get layer 0x80000000` for the render order, then
 * `get surface <id>` for each other surface: a hidden one (Android Auto
 * waiting in the background keeps its surfaces there) does not count. A unit whose surfaces
 * may not be asked (EntryNav2, nbt/platform/unit.hpp): only the manager's own do not count. */
/* The original NBT has no LayerManager: the launcher's `--screen-check` reads WalServer's
 * windows (nbt/display/screen_check.hpp). poll() answers 0 while the camera's or a video's
 * window is visible (`blocking`: its WAL id) or no z is free in front of iDrive, and 1 when
 * the table allows the manager's window or could not be read (`why` then says why: the
 * manager's own show() decides, as before the check). */
struct PhoneDisplayProbe {
    static const int kOthersMax = 8;
    // Each LayerManagerControl answers within this; the plugin polls the probe
    // every 100 ms meanwhile (dev 0.18.1: once a second, two polls per answer
    // were always past the 2 s it had, and every wake was refused).
    static const uint64_t kAnswerMs = 3000;
    int fd;
    int pid;
    uint64_t started;
    size_t used;
    char output[1024];
    int others[kOthersMax]; // the render order's surfaces other than 256
    int otherCount, otherNext;
    int blocking;    // the shown surface (WAL window) that kept iDrive from being alone, else 0
    const char *why; // else what the probe could not tell, for the log
    void reset();
    void stop();
    bool start(uint64_t now);
    int poll(uint64_t now); // -1 pending/unknown, 0 busy, 1 iDrive alone

private:
    bool spawnControl(uint64_t now, const char *what, const char *id);
    int layerDone(uint64_t now);
    int pollLayer(uint64_t now);
    int pollWindows(uint64_t now);
};
} // namespace plugin
} // namespace nbt
#endif
