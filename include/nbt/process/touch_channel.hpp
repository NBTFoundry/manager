// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_TOUCH_CHANNEL_HPP
#define NBT_PROCESS_TOUCH_CHANNEL_HPP
#include "nbt/core/unique_fd.hpp"
#include <sys/un.h>
namespace nbt {
namespace process {
// The host owns this name under the app's private state directory while it
// holds the host lock. The child inherits only the receiving descriptor.
class TouchChannel {
public:
    TouchChannel();
    ~TouchChannel();
    bool open(const char *root, const char *app);
    int fd() const {
        return fd_.get();
    }
    void spawned(bool surface);
    void close();

private:
    core::UniqueFd fd_;
    char path_[sizeof(sockaddr_un::sun_path)];
};
core::UniqueFd connectTouch(const char *root, const char *app);
} // namespace process
} // namespace nbt
#endif
