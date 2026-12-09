// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_USB_HPP
#define NBT_WORKER_PHONE_USB_HPP
#include "nbt/core/unique_fd.hpp"
#include <memory>
namespace nbt {
namespace worker {
/* Optional background USB adapter: Android AOA and Apple mux. Its public
 * methods never wait for USB I/O, connection setup or teardown. Offers
 * streams; knows no HTTP or keys. */
class PhoneUsb {
public:
    PhoneUsb();
    ~PhoneUsb();
    /* `yields`: lets the port go for a while whenever another process asks
     * for it (usb::Ownership), and never asks itself: the door's. */
    bool start(const char *carId, bool yields = false);
    void stop();
    core::UniqueFd takeStream();
    bool takeLost();
    /* iPhones are opened only while allowed (AccessoryPort::allowApple). */
    void allowApple(bool allow);
    /* The stream offered last came from an iPhone. */
    bool apple();

private:
    static void *main(void *self);
    struct State;
    std::shared_ptr<State> state_;
};
} // namespace worker
} // namespace nbt
#endif
