// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_CORE_SOCKET_HPP
#define NBT_CORE_SOCKET_HPP

#include "nbt/core/status.hpp"

#include <sys/socket.h>

namespace nbt {
namespace core {

// connect(); one a signal interrupted goes on by itself: whether it got
// through within a second. Its own file: on QNX, connect() is libsocket's.
Status connectThrough(int fd, const struct sockaddr *address, socklen_t size);

} // namespace core
} // namespace nbt

#endif
