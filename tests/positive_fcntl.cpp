// SPDX-License-Identifier: MPL-2.0
// QNX allows successful F_SETFL/F_SETFD results other than zero.
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

extern "C" int __real_fcntl(int fd, int command, ...);
extern "C" int __wrap_fcntl(int fd, int command, ...) {
    int result;
    va_list arguments;
    va_start(arguments, command);
    if (command == F_GETFL || command == F_GETFD || command == F_GETOWN) {
        result = __real_fcntl(fd, command);
    } else if (command == F_SETLK || command == F_SETLKW || command == F_GETLK) {
        result = __real_fcntl(fd, command, va_arg(arguments, struct flock *));
    } else {
        result = __real_fcntl(fd, command, va_arg(arguments, int));
    }
    va_end(arguments);
    const char *mode = getenv("NBT_TEST_FCNTL_POSITIVE");
    if (result >= 0 && (command == F_SETFL || command == F_SETFD) && mode) {
        int type = 0;
        socklen_t size = sizeof(type);
        const int saved = errno;
        const bool socket = getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) == 0;
        errno = saved;
        if (strcmp(mode, "socket") || socket) {
            return 1;
        }
    }
    return result;
}
