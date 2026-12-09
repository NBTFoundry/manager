// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_USB_OWNERSHIP_HPP
#define NBT_USB_OWNERSHIP_HPP
#include "nbt/core/unique_fd.hpp"
namespace nbt {
namespace usb {
/* One cooperating USB owner across processes. QNX uses a local name claim
 * (released by the kernel on exit); host tests use a locked regular file. */
class Ownership {
public:
    Ownership();
    /* `ask`: when another process holds it, leave word that it is wanted. An
     * owner that yields (the phone's door, takeWanted()) then lets go. */
    bool acquire(bool ask = true);
    /* Somebody asked since the last call. */
    static bool takeWanted();
    void release();
    void markAccessoryApp() const;
    bool takeAccessoryApp() const;
    ~Ownership() {
        release();
    }

private:
    core::UniqueFd fd_;
    void *claim_; // QNX name_attach_t, hidden from host/consumer headers
};
} // namespace usb
} // namespace nbt
#endif
