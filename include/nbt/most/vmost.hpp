// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MOST_VMOST_HPP
#define NBT_MOST_VMOST_HPP

#include "nbt/dsi.h"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace most {

class DsiClient;

/* DsiClient on a unit whose MOST service is vmostd (platform::kVmost: EntryNav2,
 * docs/controller-input.md, "vmostd"). It answers DSYSMOSTServer's requests in the same
 * payloads, so that MostInput and MostService are the same on every unit; no other DSI
 * interface exists here. One client per process, as BMW's library has one connection. */
namespace vmost {

int start(DsiClient *owner, const char *library, const char *interface, const char *role, int major,
          int minor, const nbt_dsi_handlers *handlers);
bool attached(const DsiClient *owner);
int request(const DsiClient *owner, unsigned request, const unsigned char *payload, size_t length);
int notify(const DsiClient *owner, uint32_t attribute);

} // namespace vmost
} // namespace most
} // namespace nbt

#endif
