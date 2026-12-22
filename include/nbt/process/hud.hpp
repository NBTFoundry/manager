// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_HUD_HPP
#define NBT_PROCESS_HUD_HPP
#include "nbt/app_settings.h"
#include "nbt/bridge.h"
#include "nbt/core/unique_fd.hpp"
#include "nbt/hud_wire.h"
namespace nbt {
namespace process {
class Hud {
public:
    Hud()
        : path_(), features_(), dir_(NULL), claim_(NULL), last_(0), raw_(false), output_(false),
          written_(false) {
    }
    ~Hud() {
        stop();
    }
    void prepare(const char *dir, const char *app, const nbt_bridge_requirement &need,
                 const char *caps, nbt_app_environment *env);
    int child() const {
        return child_.get();
    }
    void poll(uint64_t now, bool active);
    void stop();

private:
    bool claim();
    void selectFrame(uint64_t now, nbt_hud_packet &best, unsigned features) const;
    char path_[256], features_[256];
    const char *dir_;
    core::UniqueFd host_, child_, lock_;
    void *claim_;
    uint64_t last_;
    bool raw_, output_, written_;
};
} // namespace process
} // namespace nbt
#endif
