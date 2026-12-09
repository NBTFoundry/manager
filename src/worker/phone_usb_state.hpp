// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_USB_STATE_HPP
#define NBT_WORKER_PHONE_USB_STATE_HPP
#include "nbt/usb/accessory_port.hpp"
#include "nbt/usb/ownership.hpp"
#include "nbt/worker/phone_usb.hpp"
#include <pthread.h>
namespace nbt {
namespace worker {
/* The detached worker owns this state until physical cleanup finishes. Closing
 * Manager's front end cannot destroy resources still used by a USB callback. */
struct PhoneUsb::State {
    explicit State(const char *id);
    ~State();
    bool initialize();
    void signal();
    bool desired(bool &quit);
    void run();
    void lost();
    pthread_mutex_t mutex;
    bool wanted, quit, disconnected, appleAllowed, appleLinked;
    bool yields;         // set before the thread starts
    uint64_t yieldUntil; // the thread's own
    core::UniqueFd pending, wakeRead, wakeWrite;
    usb::Ownership ownership;
    char carId[33];
    usb::AccessoryPort port;
};
} // namespace worker
} // namespace nbt
#endif
