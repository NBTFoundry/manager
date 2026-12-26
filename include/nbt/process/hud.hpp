// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_HUD_HPP
#define NBT_PROCESS_HUD_HPP
#include "nbt/app_settings.h"
#include "nbt/bridge.h"
#include "nbt/core/unique_fd.hpp"
#include "nbt/hud_wire.h"
#include <memory>
namespace nbt {
namespace process {
// Only the app assembling a frame and the display reading the winner need
// large buffers. Never put this in a stack packet or share an app pointer.
struct VideoFrame {
    nbt_hud_frame header;
    uint8_t pixels[NBT_HUD_CANVAS_BYTES + 1]; // one extra byte detects oversize slots
};
class Hud {
public:
    Hud()
        : path_(), features_(), dir_(NULL), claim_(NULL), last_(0), raw_(false), pid_(-1),
          retry_(0), written_(false) {
    }
    ~Hud() {
        stop();
    }
    void prepare(const char *dir, const char *app, const nbt_bridge_requirement &need,
                 const char *caps, nbt_app_environment *env);
    int child() const {
        return child_.get();
    }
    int input() const {
        return streaming_ ? host_.get() : -1;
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
    static bool readVideo(const char *path, std::unique_ptr<VideoFrame> &video,
                          nbt_hud_frame &frame, uint64_t &now);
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
    bool streaming_ = false;
    size_t used_ = 0;
    std::unique_ptr<VideoFrame> video_;
    bool append(const nbt_hud_packet &piece);
    void supervise(uint64_t now);
    void shutdown();
};
} // namespace process
} // namespace nbt
#endif
