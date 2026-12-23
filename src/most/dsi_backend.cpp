// SPDX-License-Identifier: MPL-2.0
#include "nbt/most/dsi_backend.hpp"

#include "nbt/most/dsi_functions.hpp"
#include "nbt/most/vmost.hpp"
#include "nbt/platform/build.hpp"

namespace nbt {
namespace most {

const DsiBackend *dsiBackend() {
#if NBT_WAL_CODE
    static const DsiBackend functions = {dsi_functions::start, dsi_functions::attached,
                                         dsi_functions::request, dsi_functions::notify};
    if (platform::unit().mostClient == platform::kDsiFunctions) {
        return &functions;
    }
#endif
#ifndef __QNX__
    static const DsiBackend daemon = {vmost::start, vmost::attached, vmost::request, vmost::notify};
    if (platform::unit().mostClient == platform::kVmost) {
        return &daemon;
    }
#endif
    return NULL;
}

} // namespace most
} // namespace nbt
