// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/display.hpp"
#include <stdlib.h>
namespace nbt {
namespace process {
// Rasterize validated drawings into the same packed palette as maps.
void hudPixels(const nbt_hud_packet &packet, uint8_t (&pixels)[NBT_HUD_BYTES]) {
    const nbt_hud_frame &frame = packet.frame;
    if (frame.kind != NBT_HUD_DRAW) {
        memcpy(pixels, packet.pixels, NBT_HUD_BYTES);
        return;
    }
    memset(pixels, 0, NBT_HUD_BYTES);
    const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.label);
    for (unsigned i = 0; i < frame.detail; i++, p += 6) {
        int dx = int(p[2]) - p[0], dy = int(p[3]) - p[1];
        const int steps = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
        for (int j = 0; j <= (p[5] ? abs(dy) : steps); j++) {
            for (int k = 0; k <= (p[5] ? abs(dx) : 0); k++) {
                int x = p[0] + (p[5] ? (dx < 0 ? -k : k) : j * dx / (steps ? steps : 1));
                int y = p[1] + (p[5] ? (dy < 0 ? -j : j) : j * dy / (steps ? steps : 1));
                unsigned shift = 6u - 2u * (unsigned(x) % 4);
                uint8_t &v = pixels[y * 40 + x / 4];
                v = static_cast<uint8_t>((v & ~(3u << shift)) | (p[4] << shift));
            }
        }
    }
}
} // namespace process
} // namespace nbt
