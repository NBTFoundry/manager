// SPDX-License-Identifier: MPL-2.0
// Capability `capture` (bridge 1.22, docs/capture-bridge.md).
#include "nbt/process/capture_service.hpp"

#include "nbt/capture_wire.h"
#include "nbt/display/layer_manager.hpp"
#include "nbt/log.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace process {
namespace {

const size_t kHeaderSize = 54;
// A 1920x720 panel at 32 bits is 5.3 MiB.
const off_t kCopyMax = 16 * 1024 * 1024;

uint32_t le32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}

const char *copyDir() {
#ifdef NBT_TESTING
    if (getenv("NBT_TEST_CAPTURE_DIR")) {
        return getenv("NBT_TEST_CAPTURE_DIR");
    }
#endif
    return "/dev/shmem";
}

// The whole file at `path` (a regular file), unlinked once open.
uint8_t *readDump(const char *path, size_t *size) {
    const int fd = open(path, O_RDONLY);
    unlink(path);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= off_t(kHeaderSize) ||
        st.st_size > kCopyMax) {
        if (fd >= 0) {
            close(fd);
        }
        return NULL;
    }
    *size = static_cast<size_t>(st.st_size);
    uint8_t *data = static_cast<uint8_t *>(malloc(*size));
    size_t got = 0;
    while (data && got < *size) {
        const ssize_t n = read(fd, data + got, *size - got);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        got += static_cast<size_t>(n);
    }
    close(fd);
    if (data && got != *size) {
        free(data);
        data = NULL;
    }
    return data;
}

// `size` bytes in a new file at `path`, open read-only and unlinked: -1 when not.
int writeCopy(const char *path, const uint8_t *data, size_t size) {
    unlink(path);
    const int out = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    const int in = out >= 0 ? open(path, O_RDONLY) : -1;
    unlink(path);
    size_t put = 0;
    while (out >= 0 && put < size) {
        const ssize_t n = write(out, data + put, size - put);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        put += static_cast<size_t>(n);
    }
    if (out >= 0) {
        close(out);
    }
    if (in >= 0 && (put != size || fcntl(in, F_SETFD, FD_CLOEXEC))) {
        close(in);
        return -1;
    }
    return in;
}

} // namespace

bool captureKeepBand(uint8_t *bmp, size_t size, size_t *used, int *height) {
    if (!bmp || size < kHeaderSize || bmp[0] != 'B' || bmp[1] != 'M' || le32(bmp + 14) < 40) {
        return false;
    }
    const int32_t width = static_cast<int32_t>(le32(bmp + 18));
    const int32_t rows = static_cast<int32_t>(le32(bmp + 22));
    const unsigned bits = static_cast<unsigned>(bmp[28]) | static_cast<unsigned>(bmp[29]) << 8;
    const uint32_t offset = le32(bmp + 10);
    const uint32_t tall =
        rows < 0 ? static_cast<uint32_t>(-static_cast<int64_t>(rows)) : static_cast<uint32_t>(rows);
    if (width <= 0 || width > 4096 || !tall || tall > 4096 || (bits != 24 && bits != 32) ||
        bmp[26] != 1 || bmp[27] || le32(bmp + 30) || offset < kHeaderSize || offset > 4096) {
        return false;
    }
    const size_t rowBytes = (static_cast<size_t>(width) * (bits / 8) + 3) / 4 * 4;
    if (offset + rowBytes * tall > size) {
        return false;
    }
    const uint32_t band = static_cast<uint32_t>(nbt_capture_band_rows(static_cast<int>(tall)));
    // A positive height stores the bottom row first.
    const uint32_t first = rows < 0 ? 0 : tall - band;
    uint8_t *pixels = bmp + offset;
    memset(pixels, 0, rowBytes * first);
    memset(pixels + rowBytes * (first + band), 0, rowBytes * (tall - first - band));
    *used = offset + rowBytes * tall;
    *height = static_cast<int>(tall);
    return true;
}

CaptureService::CaptureService() : allowed_(0), barNative_(0), barShown_(false), copied_(false) {
}

CaptureService::~CaptureService() {
    stopThread();
}

bool CaptureService::start(const char *app, int fd) {
    barNative_ = 0;
    barShown_ = copied_ = false;
    return startThread(app, fd);
}

void CaptureService::stop() {
    stopThread();
    if (barShown_) {
        (void)display::panelBar(false, &barNative_);
        barShown_ = false;
    }
    allowed_ = 0;
}

void CaptureService::allow(bool panel) {
    allowed_ = panel ? 1 : 0;
}

void CaptureService::datagram(const uint8_t *data, size_t size) {
    nbt_capture_datagram d;
    uint8_t answer[NBT_CAPTURE_WIRE_SIZE];
    int descriptor = -1;
    uint8_t kind = NBT_CAPTURE_COPIED, argument = NBT_CAPTURE_MALFORMED;
    if (!nbt_capture_wire_decode(data, size, &d) && d.kind == NBT_CAPTURE_COPY) {
        argument = copy(&descriptor);
    } else if (!nbt_capture_wire_decode(data, size, &d) && d.kind == NBT_CAPTURE_BAR) {
        kind = NBT_CAPTURE_BAR_SET;
        argument = bar(d.argument != 0);
    }
    if (nbt_capture_wire_encode(kind, argument, answer, sizeof(answer)) > 0) {
        if (descriptor >= 0 ? !hand(answer, sizeof(answer), descriptor)
                            : !tell(answer, sizeof(answer))) {
            nbt_logf("host %s: capture answer not sent (errno %d)", app_, errno);
        }
    }
    if (descriptor >= 0) {
        close(descriptor);
    }
}

uint8_t CaptureService::copy(int *descriptor) {
    if (!allowed_) {
        return NBT_CAPTURE_UNAVAILABLE;
    }
    char dump[128], out[128];
    const long pid = static_cast<long>(getpid());
    snprintf(dump, sizeof(dump), "%s/nbt-capture-%ld.bmp", copyDir(), pid);
    snprintf(out, sizeof(out), "%s/nbt-capture-%ld.copy", copyDir(), pid);
    unlink(dump);
    size_t size = 0, used = 0;
    int height = 0;
    uint8_t *data = display::dumpHmi(dump) ? readDump(dump, &size) : NULL;
    unlink(dump);
    if (data && captureKeepBand(data, size, &used, &height)) {
        *descriptor = writeCopy(out, data, used);
    }
    free(data);
    if (*descriptor < 0) {
        nbt_logf("host %s: no copy of iDrive's favourites bar (errno %d)", app_, errno);
        return NBT_CAPTURE_UNAVAILABLE;
    }
    if (!copied_) {
        copied_ = true;
        nbt_logf("host %s: iDrive's favourites bar copied (%d of %d rows)", app_,
                 nbt_capture_band_rows(height), height);
    }
    return NBT_CAPTURE_OK;
}

uint8_t CaptureService::bar(bool visible) {
    if (!allowed_) {
        return NBT_CAPTURE_UNAVAILABLE;
    }
    const int result = display::panelBar(visible, &barNative_);
    if (result) {
        nbt_logf("host %s: bar not %s: %s", app_, visible ? "shown" : "hidden",
                 result < 0 ? "no window on it" : "LayerManager refused");
        return result < 0 ? NBT_CAPTURE_UNAVAILABLE : NBT_CAPTURE_FAILED;
    }
    barShown_ = visible;
    return NBT_CAPTURE_OK;
}

} // namespace process
} // namespace nbt
