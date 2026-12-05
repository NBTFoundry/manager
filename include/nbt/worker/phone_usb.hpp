// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_USB_HPP
#define NBT_WORKER_PHONE_USB_HPP
#include "nbt/core/unique_fd.hpp"
#include "nbt/usb/accessory_port.hpp"
#include "nbt/usb/ownership.hpp"
#include <pthread.h>
namespace nbt {
namespace worker {
/* Android AOA and Apple mux adapters. Offers an established byte stream; knows no HTTP or keys. */
class PhoneUsb {
public:
    PhoneUsb();
    ~PhoneUsb();
    bool start(const char *carId);
    void stop();
    core::UniqueFd takeStream();
    bool takeLost();

private:
    static void *main(void *self);
    void run();
    bool stopping();
    pthread_mutex_t mutex_;
    pthread_t thread_;
    bool running_, stop_, lost_;
    core::UniqueFd pending_, wakeRead_, wakeWrite_;
    usb::Ownership ownership_;
    char carId_[33];
    usb::AccessoryPort port_;
};
} // namespace worker
} // namespace nbt
#endif
