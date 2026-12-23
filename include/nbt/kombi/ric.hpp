// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_KOMBI_RIC_HPP
#define NBT_KOMBI_RIC_HPP
#include <stddef.h>
#include <stdint.h>
namespace nbt {
namespace kombi {
struct Command {
    uint16_t method;
    uint8_t bytes[128];
    size_t size;
};
enum { SetupCount = 11, CancelCount = 7 };
bool guidance(Command &body, uint32_t handle, bool stop, unsigned index);
} // namespace kombi
} // namespace nbt
#endif
