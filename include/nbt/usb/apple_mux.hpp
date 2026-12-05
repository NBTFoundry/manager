// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_USB_APPLE_MUX_HPP
#define NBT_USB_APPLE_MUX_HPP
#include <stddef.h>
#include <stdint.h>
#include <vector>
namespace nbt {
namespace usb {
/* A single app stream on the Apple USB multiplexing interface. No lockdown,
 * trust records or service launch. Caller enforces deadlines and ownership. */
class AppleMux {
public:
    static const uint16_t kPort = 17651;
    AppleMux();
    void start();
    bool ingest(const uint8_t *data, size_t size);
    bool ready() const {
        return state_ == Connected;
    }
    /* Nothing listens on the phone (its app is closed): connect() asks again
     * on the same USB link. */
    bool refused() const {
        return state_ == Refused;
    }
    bool connect();
    size_t writable() const;
    bool send(const uint8_t *data, size_t size);
    bool finish(); // queue an app-stream RST after pending packets, before releasing USB
    const std::vector<uint8_t> &output() const {
        return output_;
    }
    size_t outputSize() const;
    void sent();
    const std::vector<uint8_t> &input() const {
        return input_;
    }
    bool consumed(size_t size);

private:
    enum State { Version, Connecting, Connected, Refused } state_;
    bool packet(const uint8_t *data, size_t size);
    bool enqueue(uint32_t protocol, const uint8_t *data, size_t size);
    bool tcp(uint8_t flags, const uint8_t *data, size_t size);
    unsigned version_;
    uint16_t muxTx_, muxRx_, source_;
    uint32_t tx_, acknowledged_, rx_, window_;
    std::vector<uint8_t> pending_, output_, input_;
};
} // namespace usb
} // namespace nbt
#endif
