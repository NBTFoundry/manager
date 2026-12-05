// SPDX-License-Identifier: MPL-2.0
#include "nbt/usb/ownership.hpp"
#include "nbt/storage/byte_lock.hpp"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#ifdef __QNX__
#include <sys/dispatch.h>
#endif
namespace nbt {
namespace usb {
namespace {
pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
bool held = false;
} // namespace
Ownership::Ownership() : claim_(NULL) {
}
bool Ownership::acquire() {
    pthread_mutex_lock(&mutex);
    bool ok = false;
    if (!held && !fd_.valid() && !claim_) {
#ifdef __QNX__
        // /dev/shmem is not a filesystem lock: QNX reports two links and
        // rejects F_SETLK with ENOSYS. A name claim is exclusive and dies
        // with its owning process, including a crash or SIGKILL.
        claim_ = name_attach(NULL, "nbt-manager.aoa-owner", 0);
        held = ok = claim_ != NULL;
#else
        char path[80];
        snprintf(path, sizeof(path), "/tmp/nbt-manager.aoa-owner.%lu",
                 static_cast<unsigned long>(geteuid()));
        int flags = O_RDWR | O_CREAT | O_NONBLOCK;
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#endif
        core::UniqueFd fd(open(path, flags, 0600));
        struct stat named;
        struct stat st;
        if (fd.valid() && !lstat(path, &named) && S_ISREG(named.st_mode) && !fstat(fd.get(), &st) &&
            named.st_dev == st.st_dev && named.st_ino == st.st_ino && S_ISREG(st.st_mode) &&
            st.st_uid == geteuid() && !(st.st_mode & 0077) && st.st_nlink == 1 &&
            fcntl(fd.get(), F_SETFD, FD_CLOEXEC) >= 0 &&
            storage::ByteLock::set(fd.get(), F_WRLCK, 0)) {
            fd_ = std::move(fd);
            held = ok = true;
        }
#endif
    }
    pthread_mutex_unlock(&mutex);
    return ok;
}
void Ownership::release() {
    pthread_mutex_lock(&mutex);
    if (claim_) {
#ifdef __QNX__
        (void)name_detach(static_cast<name_attach_t *>(claim_), 0);
#endif
        claim_ = NULL;
        held = false;
    }
    if (fd_.valid()) {
        fd_.reset();
        held = false;
    }
    pthread_mutex_unlock(&mutex);
}
} // namespace usb
} // namespace nbt
