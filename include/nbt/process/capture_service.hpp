// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_CAPTURE_SERVICE_HPP
#define NBT_PROCESS_CAPTURE_SERVICE_HPP

/* A host's part of capability `capture` (bridge 1.22, docs/capture-bridge.md):
 * for the application that holds the panel (`panel`), copies of iDrive's
 * favourites bar (the top band of surface 256, every other row zeroed) and its
 * bar surface shown or hidden, on a thread of its own
 * (process/channel_thread.hpp). */

#include "nbt/process/channel_thread.hpp"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace process {

/* LayerManager's dump of the panel (`bmp`, `size` bytes) with every row but
 * the band's (nbt_capture_band_rows) zeroed, in place: false when it is not
 * an uncompressed 24- or 32-bit BMP whose pixels it holds. `used` receives
 * the bytes up to the last row, `height` the panel's height. */
bool captureKeepBand(uint8_t *bmp, size_t size, size_t *used, int *height);

class CaptureService : public ChannelThread {
public:
    CaptureService();
    ~CaptureService();
    bool start(const char *app, int fd);
    void stop();
    /* Whether the application holds the panel (NBT_PANEL): without, nothing
     * is copied or shown. */
    void allow(bool panel);

private:
    void datagram(const uint8_t *data, size_t size);
    uint8_t copy(int *descriptor);
    uint8_t bar(bool visible);

    volatile int allowed_;
    long long barNative_; // the bar's window its regions were set for
    bool barShown_, copied_;
};

} // namespace process
} // namespace nbt

#endif
