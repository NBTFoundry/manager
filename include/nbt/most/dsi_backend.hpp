// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MOST_DSI_BACKEND_HPP
#define NBT_MOST_DSI_BACKEND_HPP

#include "nbt/dsi.h"
#include "nbt/platform/unit.hpp"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace most {

class DsiClient;

/* What stands behind DsiClient where it is not BMW's C++ classes (platform::MostClient). */
struct DsiBackend {
    int (*start)(DsiClient *owner, const char *library, const char *interface, const char *role,
                 int major, int minor, const nbt_dsi_handlers *handlers);
    bool (*attached)(const DsiClient *owner);
    int (*request)(const DsiClient *owner, unsigned request, const unsigned char *payload,
                   size_t length);
    int (*notify)(const DsiClient *owner, uint32_t attribute);
};

/* This unit's; NULL: the C++ classes, all that NBT EVO's builds carry. */
const DsiBackend *dsiBackend();

} // namespace most
} // namespace nbt

#endif
