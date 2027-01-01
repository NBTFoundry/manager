// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_HUD_HPP
#define NBT_PROCESS_HUD_HPP
#include "nbt/app_settings.h"
#include "nbt/bridge.h"
#include "nbt/core/unique_fd.hpp"
#include "nbt/hud_wire.h"
#include "nbt/process/cluster_turn.hpp"
namespace nbt {
namespace process {
class Hud {
public:
    Hud()
        : path_(), features_(), dir_(NULL), claim_(NULL), last_(0), raw_(false), pid_(-1),
          retry_(0), written_(false), turn_() {
    }
    ~Hud() {
        stop();
    }
    void prepare(const char *dir, const char *app, const nbt_bridge_requirement &need,
                 const char *caps, nbt_app_environment *env);
    /* For the application's own writes to the cluster; NULL without any. */
    ClusterTurn *turn() {
        return raw_ ? &turn_ : NULL;
    }
    int child() const {
        return child_.get();
    }
    void poll(uint64_t now, bool active);
    void stop();

    static int run(const char *dir);
    struct Queue {
        char current[256];
        uint64_t until;
        unsigned priority;
    };
    static void selectFrame(const char *dir_, uint64_t now, nbt_hud_packet &best, unsigned features,
                            Queue &queue);

private:
    bool claim();

    char path_[256], features_[256];
    const char *dir_;
    core::UniqueFd host_, child_, lock_;
    void *claim_;
    uint64_t last_;
    bool raw_;
    pid_t pid_;
    uint64_t retry_;
    bool written_;
    ClusterTurn turn_;
    void supervise(uint64_t now);
    void shutdown();
};
} // namespace process
} // namespace nbt
#endif
