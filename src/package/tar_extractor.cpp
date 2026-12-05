// SPDX-License-Identifier: MPL-2.0
/* The strict ustar extractor of NBTMGR2's asset archives (PROTOCOL.md
 * "Assets"). */
#include "nbt/package/tar_extractor.hpp"
#include "nbt/package/tar_header.hpp"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace package {
namespace {

core::Status failure(const char *message) {
    return core::Status::error(EINVAL, message);
}

// Makes the folders above `path + start` (all within `path`), 0700.
int makeParents(char *path, size_t start) {
    for (char *slash = strchr(path + start, '/'); slash; slash = strchr(slash + 1, '/')) {
        struct stat st;
        *slash = 0;
        const int made = mkdir(path, 0700);
        const bool ok = !made || (errno == EEXIST && !lstat(path, &st) && S_ISDIR(st.st_mode));
        *slash = '/';
        if (!ok) {
            return -1;
        }
    }
    return 0;
}

} // namespace

TarExtractor::TarExtractor(const char *dir, Observe observe, void *context)
    : dir_(dir), start_(dir ? strlen(dir) + 1 : 0), filled_(0), state_(kHeader), left_(0),
      padding_(0), endBytes_(0), out_(-1), mode_(0), entries_(0), files_(0), failed_(false),
      observe_(observe), context_(context), entry_(), offset_(0) {
    path_[0] = 0;
    if (dir_ && start_ + NBT_ASSET_PATH_MAX < sizeof(path_)) {
        memcpy(path_, dir_, start_ - 1);
        path_[start_ - 1] = '/';
    } else if (dir_) {
        failed_ = true;
    }
}

TarExtractor::~TarExtractor() {
    if (out_ >= 0) {
        close(out_);
    }
}

core::Status TarExtractor::fail(const char *message) {
    failed_ = true;
    return failure(message);
}

core::Status TarExtractor::consume(void *self, const uint8_t *data, size_t count) {
    return static_cast<TarExtractor *>(self)->take(data, count);
}

core::Status TarExtractor::take(const uint8_t *data, size_t count) {
    while (count) {
        if (failed_) {
            return failure("invalid asset archive");
        }
        size_t n = 0;
        core::Status status;
        switch (state_) {
        case kHeader:
            n = count < sizeof(block_) - filled_ ? count : sizeof(block_) - filled_;
            memcpy(block_ + filled_, data, n);
            filled_ += n;
            if (filled_ == sizeof(block_)) {
                filled_ = 0;
                status = header();
            }
            break;
        case kData:
            n = count < left_ ? count : static_cast<size_t>(left_);
            if (out_ >= 0) {
                for (size_t done = 0; done < n;) {
                    const ssize_t w = write(out_, data + done, n - done);
                    if (w < 0 && errno == EINTR) {
                        continue;
                    }
                    if (w <= 0) {
                        failed_ = true;
                        return core::Status::error(w < 0 ? errno : EIO, "asset write failed");
                    }
                    done += static_cast<size_t>(w);
                }
            }
            if (observe_) {
                status = observe_(context_, entry_, offset_, data, n);
                if (!status.ok()) {
                    failed_ = true;
                    return status;
                }
                offset_ += n;
            }
            left_ -= n;
            if (!left_) {
                status = closeFile();
                state_ = padding_ ? kPadding : kHeader;
            }
            break;
        case kPadding:
            n = count < padding_ ? count : padding_;
            padding_ -= n;
            if (!padding_) {
                state_ = kHeader;
            }
            break;
        case kEnd: // everything after the first end block is zeros
            n = count;
            if (!tarZeros(data, n)) {
                return fail("invalid asset archive");
            }
            endBytes_ += n;
            break;
        }
        if (!status.ok()) {
            failed_ = true;
            return status;
        }
        data += n;
        count -= n;
    }
    return core::Status();
}

core::Status TarExtractor::header() {
    if (tarZeros(block_, sizeof(block_))) {
        state_ = kEnd;
        return core::Status();
    }
    TarEntry entry;
    if (++entries_ > NBT_ASSETS_MAX || !tarHeader(block_, entry)) {
        return fail("invalid asset archive");
    }
    if (dir_) {
        memcpy(path_ + start_, entry.path, strlen(entry.path) + 1);
    }
    if (entry.folder) {
        return open(true, false);
    }
    const core::Status status = open(false, entry.executable);
    if (!status.ok()) {
        return status;
    }
    if (observe_) {
        strcpy(entry_, entry.path);
        offset_ = 0;
        const core::Status observed = observe_(context_, entry_, entry.size, NULL, 0);
        if (!observed.ok()) {
            return observed;
        }
    }
    ++files_;
    left_ = entry.size;
    padding_ = static_cast<size_t>((512 - left_ % 512) % 512);
    if (!left_) {
        state_ = kHeader;
        return closeFile();
    }
    state_ = kData;
    return core::Status();
}

core::Status TarExtractor::open(bool folder, bool executable) {
    if (!dir_) {
        return core::Status();
    }
    if (makeParents(path_, start_)) {
        return core::Status::error(errno ? errno : EIO, "cannot create asset folder");
    }
    if (folder) {
        struct stat st;
        if (mkdir(path_, 0700) && (errno != EEXIST || lstat(path_, &st) || !S_ISDIR(st.st_mode))) {
            return core::Status::error(errno ? errno : EIO, "cannot create asset folder");
        }
        return core::Status();
    }
    int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    mode_ = executable ? 0700 : 0600;
    out_ = ::open(path_, flags, mode_);
    if (out_ < 0) {
        return core::Status::error(errno ? errno : EIO, "cannot create asset");
    }
    return core::Status();
}

core::Status TarExtractor::closeFile() {
    if (out_ < 0) {
        return core::Status();
    }
    const bool ok = !fchmod(out_, mode_) && !fsync(out_);
    const int error = errno;
    const bool closed = !close(out_);
    out_ = -1;
    if (!ok || !closed) {
        return core::Status::error(!ok ? (error ? error : EIO) : (errno ? errno : EIO),
                                   "asset write failed");
    }
    return core::Status();
}

core::Status TarExtractor::finish() {
    if (failed_ || state_ != kEnd || endBytes_ < sizeof(block_) || !files_) {
        return fail("invalid asset archive");
    }
    return core::Status();
}

} // namespace package
} // namespace nbt
