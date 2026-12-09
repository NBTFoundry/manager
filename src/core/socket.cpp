// SPDX-License-Identifier: MPL-2.0
#include "nbt/core/socket.hpp"
#include "nbt/core/system.hpp"

#include <errno.h>

namespace nbt {
namespace core {

Status connectThrough(int fd, const struct sockaddr *address, socklen_t size) {
    if (!connect(fd, address, size)) {
        return Status();
    }
    if (errno != EINTR) {
        return Status::fromErrno("connect failed");
    }
    Result<uint64_t> now = monotonicMs();
    Status status = now.get() ? waitForFd(fd, true, now.value() + 1000u) : now.status();
    int error = 0;
    socklen_t length = sizeof(error);
    if (status.ok() && getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length)) {
        status = Status::fromErrno("connect result unknown");
    }
    return !status.ok() || !error ? status : Status::error(error, "connect failed");
}

} // namespace core
} // namespace nbt
