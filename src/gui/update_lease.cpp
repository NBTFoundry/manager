// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/update_lease.hpp"

#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

namespace nbt {
namespace gui {

int acquireUpdateLease(int readyFd, int leaseFd) {
    if (readyFd < 0) {
        return 0;
    }
    struct stat st;
    struct flock lock;
    memset(&lock, 0, sizeof(lock));
    lock.l_type = F_RDLCK;
    lock.l_whence = SEEK_SET;
    if (fstat(leaseFd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        fcntl(leaseFd, F_SETLK, &lock) || fcntl(leaseFd, F_SETFD, FD_CLOEXEC) ||
        fcntl(readyFd, F_SETFD, FD_CLOEXEC)) {
        return -1;
    }
    return 0;
}

} // namespace gui
} // namespace nbt
