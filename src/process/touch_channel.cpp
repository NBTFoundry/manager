// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/touch_channel.hpp"
#include "nbt/storage/path_open.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
namespace nbt {
namespace process {
namespace {
bool address(const char *root, const char *app, sockaddr_un &addr) {
    if (!root || !storage::SafePathOpen::validApp(app) || !strcmp(app, "manager")) {
        return false;
    }
    addr.sun_family = AF_UNIX;
    const int n =
        snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/state/%s/touch.sock", root, app);
    return n > 0 && static_cast<size_t>(n) < sizeof(addr.sun_path);
}
core::UniqueFd localSocket() {
    core::UniqueFd fd(socket(AF_UNIX, SOCK_DGRAM, 0));
    if (fd.valid() && (fcntl(fd.get(), F_SETFD, FD_CLOEXEC) == -1 ||
                       fcntl(fd.get(), F_SETFL, O_NONBLOCK) == -1)) {
        fd.reset();
    }
    return fd;
}
} // namespace
TouchChannel::TouchChannel() : fd_(), path_() {
}
TouchChannel::~TouchChannel() {
    close();
}
bool TouchChannel::open(const char *root, const char *app) {
    close();
    sockaddr_un addr = sockaddr_un();
    if (!address(root, app, addr)) {
        return false;
    }
    struct stat st;
    if (lstat(addr.sun_path, &st) == 0) {
        if (!S_ISSOCK(st.st_mode) || st.st_uid != geteuid() || unlink(addr.sun_path)) {
            return false;
        }
    } else if (errno != ENOENT) {
        return false;
    }
    core::UniqueFd fd = localSocket();
    if (!fd.valid() || bind(fd.get(), reinterpret_cast<sockaddr *>(&addr), sizeof(addr))) {
        return false;
    }
    strcpy(path_, addr.sun_path);
    fd_ = std::move(fd);
    return true;
}
void TouchChannel::spawned(bool surface) {
    fd_.reset();
    if (!surface) {
        close();
    }
}
void TouchChannel::close() {
    fd_.reset();
    if (path_[0]) {
        (void)unlink(path_);
        path_[0] = 0;
    }
}
core::UniqueFd connectTouch(const char *root, const char *app) {
    sockaddr_un addr = sockaddr_un();
    core::UniqueFd fd;
    if (address(root, app, addr)) {
        fd = localSocket();
        if (fd.valid() && connect(fd.get(), reinterpret_cast<sockaddr *>(&addr), sizeof(addr))) {
            fd.reset();
        }
    }
    return fd;
}
} // namespace process
} // namespace nbt
