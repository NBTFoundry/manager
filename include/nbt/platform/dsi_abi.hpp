// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLATFORM_DSI_ABI_HPP
#define NBT_PLATFORM_DSI_ABI_HPP

namespace nbt {
namespace platform {
namespace dsi_abi {

/* ARM32 GNU ABI layout observed in libsys_dsi_colibry.gpp.so.8
 * (SHA-256 f559c5c1455ed62e376ec72fdb77d5211b748bc9167f9c6866083db1515d19b4).
 * Allocations include margin; field offsets are exact. See
 * docs/head-unit-interfaces.md for the functions that establish them. */
enum {
    kConnectionBytes = 0x8c + 64,
    kClientBytes = 0x14c + 64,
    kStreamBytes = 0xbc + 64,
    kClientParty = 0x110,
    kServerParty = 0x118,
    kClientChannel = 0x130,
    kClientSocket = 0x138,
    kClientIpcFd = 0x140,
    kInputStreamLength = 0x08,
    kInputStreamPayload = 0x10,
    kInputStreamType = 0x44,
    kInputStreamId = 0x48,
    kInputStreamSequence = 0x4c,
    kVtableSlots = 8,
    kSlotAttached = 3,
    kSlotDetached = 4,
    kSlotData = 7
};

} // namespace dsi_abi

/* BMW's C functions under its DSI classes, the original NBT's libsys_dsi_base.so.2 (x86,
 * SHA-256 4208b5346ccb24b7458153e1fe72d070d62a2713051314513df8421d64805044): DSIClientInit
 * clears kClientBytes; the callbacks are set after it (docs/controller-input.md). Pointers
 * are 4 bytes there; host tests (tests/fake_dsi.c) widen what follows a pointer. */
namespace dsi_c_abi {
enum {
    kClientBytes = 0xe0,
    kClientMargin = 64,
    kOnAttached = 0xcc,                         // void (*)(client): server attached
    kOnDetached = kOnAttached + sizeof(void *), // 0xd0, void (*)(client): server gone
    kOnData = kOnAttached + 2 * sizeof(void *), // 0xd4, (client, stream, const header *, token)
    kHeaderBytes = 16,                          // u32 0, type, id, sequence
    kStreamBytes = 0x40,
    kStreamCapacity = 0x00,
    kStreamSize = 0x04, // bytes in the buffer, the header's included
    kStreamRead = 0x0c,
    kStreamBuffer = 0x10,
    kStreamError = kStreamBuffer + sizeof(void *) // 0x14
};
} // namespace dsi_c_abi

} // namespace platform
} // namespace nbt

#endif
