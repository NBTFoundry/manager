// SPDX-License-Identifier: MPL-2.0
/* The strict ustar extractor of NBTMGR2's asset archives (PROTOCOL.md
 * "Assets"). */
#include "nbt/package/tar_extractor.hpp"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace package {
namespace {

// ustar header fields (POSIX pax "ustar Interchange Format").
const size_t kName = 0, kNameSize = 100, kMode = 100, kSize = 124, kChecksum = 148, kType = 156,
             kLink = 157, kMagic = 257, kPrefix = 345, kPrefixSize = 155;

core::Status failure(const char *message) {
    return core::Status::error(EINVAL, message);
}

bool nameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
           c == '_' || c == '-' || c == '+';
}

// 1-8 names of 1-64 name characters, joined by '/', none starting with '.'.
bool validPath(const char *path) {
    const size_t length = strlen(path);
    unsigned parts = 0;
    if (!length || length > NBT_ASSET_PATH_MAX) {
        return false;
    }
    for (const char *part = path;; ++part) {
        const char *end = strchr(part, '/');
        const size_t n = end ? static_cast<size_t>(end - part) : strlen(part);
        if (!n || n > NBT_ASSET_NAME_MAX || part[0] == '.' || ++parts > NBT_ASSET_DEPTH_MAX) {
            return false;
        }
        for (size_t i = 0; i < n; ++i) {
            if (!nameChar(part[i])) {
                return false;
            }
        }
        if (!end) {
            return true;
        }
        part = end;
    }
}

// An octal number field: optional leading spaces, 1+ digits, then only NULs
// or spaces. Base-256 and values above 2^40 are refused.
bool octal(const unsigned char *field, size_t size, uint64_t *out) {
    size_t i = 0;
    uint64_t value = 0;
    while (i < size && field[i] == ' ') {
        ++i;
    }
    const size_t first = i;
    for (; i < size && field[i] >= '0' && field[i] <= '7'; ++i) {
        value = value * 8 + (field[i] - '0');
        if (value > (1ull << 40)) {
            return false;
        }
    }
    if (i == first) {
        return false;
    }
    for (; i < size; ++i) {
        if (field[i] && field[i] != ' ') {
            return false;
        }
    }
    *out = value;
    return true;
}

// A name field: up to its size, or to its first NUL with only NULs after it.
bool text(const unsigned char *field, size_t size, size_t *length) {
    size_t n = 0;
    while (n < size && field[n]) {
        ++n;
    }
    for (size_t i = n; i < size; ++i) {
        if (field[i]) {
            return false;
        }
    }
    *length = n;
    return true;
}

bool zeros(const unsigned char *data, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (data[i]) {
            return false;
        }
    }
    return true;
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

TarExtractor::TarExtractor(const char *dir)
    : dir_(dir), start_(dir ? strlen(dir) + 1 : 0), filled_(0), state_(kHeader), left_(0),
      padding_(0), endBytes_(0), out_(-1), mode_(0), entries_(0), files_(0), failed_(false) {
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
            if (!zeros(data, n)) {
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
    if (zeros(block_, sizeof(block_))) {
        state_ = kEnd;
        return core::Status();
    }
    unsigned sum = 0;
    for (size_t i = 0; i < sizeof(block_); ++i) {
        sum += i >= kChecksum && i < kChecksum + 8 ? ' ' : block_[i];
    }
    uint64_t checksum = 0, size = 0, mode = 0;
    const unsigned char type = block_[kType];
    size_t prefix = 0, name = 0, link = 0;
    if (!octal(block_ + kChecksum, 8, &checksum) || checksum != sum ||
        memcmp(block_ + kMagic,
               "ustar\0"
               "00",
               8) ||
        !octal(block_ + kSize, 12, &size) || !octal(block_ + kMode, 8, &mode) ||
        (type != '0' && type != 0 && type != '5') || (type == '5' && size) ||
        size > NBT_ASSETS_SIZE_MAX || ++entries_ > NBT_ASSETS_MAX ||
        !text(block_ + kName, kNameSize, &name) || !text(block_ + kPrefix, kPrefixSize, &prefix) ||
        !text(block_ + kLink, 100, &link) || link) {
        return fail("invalid asset archive");
    }
    char path[NBT_ASSET_PATH_MAX + 2];
    size_t length = 0;
    if (prefix + 1 + name >= sizeof(path)) {
        return fail("invalid asset archive");
    }
    if (prefix) {
        memcpy(path, block_ + kPrefix, prefix);
        path[prefix] = '/';
        length = prefix + 1;
    }
    memcpy(path + length, block_ + kName, name);
    length += name;
    if (type == '5' && length && path[length - 1] == '/') {
        --length; // tar names a folder "name/"
    }
    path[length] = 0;
    if (!validPath(path)) {
        return fail("invalid asset archive");
    }
    if (dir_) {
        memcpy(path_ + start_, path, length + 1);
    }
    if (type == '5') {
        return open(true, false);
    }
    const core::Status status = open(false, (mode & 0100) != 0);
    if (!status.ok()) {
        return status;
    }
    ++files_;
    left_ = size;
    padding_ = static_cast<size_t>((512 - size % 512) % 512);
    if (!size) {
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
