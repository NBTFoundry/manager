// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MOST_DSI_FUNCTIONS_HPP
#define NBT_MOST_DSI_FUNCTIONS_HPP

#include "nbt/dsi.h"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace most {

class DsiClient;

/* DsiClient on a unit whose DSI library is driven through BMW's C functions
 * (platform::kDsiFunctions: the original NBT, docs/controller-input.md): one
 * client per DsiClient, on its own thread running DSIClientRun, as HmiMain3D's
 * own clients run. Same promises as DsiClient's members of the same names. */
namespace dsi_functions {

int start(DsiClient *owner, const char *library, const char *interface, const char *role, int major,
          int minor, const nbt_dsi_handlers *handlers);
bool attached(const DsiClient *owner);
int request(const DsiClient *owner, unsigned request, const unsigned char *payload, size_t length);
int notify(const DsiClient *owner, uint32_t attribute);

} // namespace dsi_functions
} // namespace most
} // namespace nbt

#endif
