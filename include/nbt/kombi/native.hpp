// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_KOMBI_NATIVE_HPP
#define NBT_KOMBI_NATIVE_HPP
#include "nbt/hud_wire.h"

namespace nbt {
namespace kombi {
enum class Vehicle {
    Unknown,
    Parked,
    Driving,
    LeavingPark,
    ParkingView,
    FactoryNavigation,
    OtherProducer
};
enum class Finish { ClearOwnFrame, Yield, Interrupted };
// These are host dependencies. No vehicle observations or device endpoints
// are accepted from the application channel.
class Guard {
public:
    virtual ~Guard() = default;
    virtual Vehicle read() = 0;
    bool permits(bool cleanup) {
        const Vehicle state = read();
        return state == Vehicle::Parked || state == Vehicle::Driving ||
               (cleanup && state == Vehicle::LeavingPark);
    }
};
class Receiver {
public:
    virtual ~Receiver() = default;
    // A local precondition check only. Discovery may require bus traffic.
    virtual bool ready() {
        return true;
    }
    // A previous session may need to finish before any new guidance.
    virtual bool pending() const {
        return false;
    }
    virtual void recover() {
    }
    virtual uint8_t discover() = 0;
    virtual bool start(uint8_t target) = 0;
    virtual bool service() = 0;
    virtual bool write(const uint8_t *pixels, size_t size) = 0;
    virtual bool close(Finish reason) = 0;
};
uint64_t timeMs();
struct Image {
    const uint8_t *pixels;
    unsigned width, height;
    // A native frame is already fitted. The SDK canvas is centre-cropped
    // to the receiver aspect ratio before sampling.
    const uint8_t *pixel(unsigned x, unsigned y, unsigned w, unsigned h) const;
};
bool dimensions(uint8_t target, unsigned &w, unsigned &h);
// The Supra HUD uses native guidance widgets. Only its cluster takes PiP.
inline bool pipTarget(bool j29, uint8_t target) {
    return j29 ? target == NBT_HUD_460_237 : target == NBT_HUD_277_160 || target == NBT_HUD_620_313;
}
bool compose(uint8_t target, uint16_t counter, const uint8_t *pixels, size_t size, uint8_t *screen,
             size_t stride, size_t capacity);

class Surface {
public:
    virtual ~Surface() = default;
    virtual bool create() = 0;
    virtual bool show(uint8_t target, const uint8_t *pixels, size_t size) = 0;
    virtual bool destroy() = 0;
};
} // namespace kombi
} // namespace nbt
#endif
