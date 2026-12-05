// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_USB_OWNERSHIP_HPP
#define NBT_USB_OWNERSHIP_HPP
#include "nbt/core/unique_fd.hpp"
namespace nbt {
namespace usb {
/* One cooperating AOA owner across processes. Never unlink the locked inode. */
class Ownership {
public:
    bool acquire();
    void release();
    ~Ownership() {
        release();
    }

private:
    core::UniqueFd fd_;
};
} // namespace usb
} // namespace nbt
#endif
