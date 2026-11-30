// SPDX-License-Identifier: MPL-2.0
#include "probes.hpp"

#include "nbt/app/files.hpp"
#include "nbt/app/log.hpp"

#include <memory>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace selftest {
namespace {

const uint64_t kCarDataMs = 5000;
const char *const kCarData[] = {"driving.speedActual", "sensors.temperatureExterior"};

bool declares(const char *declared, const char *name, size_t length) {
    for (const char *cap = declared; *cap;) {
        const char *end = strchr(cap, ',');
        const size_t n = end ? static_cast<size_t>(end - cap) : strlen(cap);
        if (n == length && !memcmp(cap, name, n)) {
            return true;
        }
        cap += n + (end ? 1 : 0);
    }
    return false;
}

} // namespace

void checkBridge(const nbt::app::Lifecycle &lifecycle, const char *declared, Report &report) {
    char missing[Report::kDetailMax + 1] = "";
    unsigned count = 0, absent = 0;
    for (const char *cap = declared; *cap;) {
        const char *end = strchr(cap, ',');
        const size_t length = end ? static_cast<size_t>(end - cap) : strlen(cap);
        char name[32];
        if (length && length < sizeof(name)) {
            memcpy(name, cap, length);
            name[length] = 0;
            ++count;
            if ((strcmp(name, "files") && !lifecycle.has_cap(name)) ||
                (!strcmp(name, "touch") && lifecycle.touch_fd() < 0)) {
                const size_t used = strlen(missing);
                snprintf(missing + used, sizeof(missing) - used, "%s%s", absent++ ? "," : "", name);
            }
        }
        cap += length + (end ? 1 : 0);
    }
    if (absent) {
        report.set("bridge", kFail, "missing %s", missing);
    } else {
        report.set("bridge", kPass, "%u capabilities", count);
    }
}

void checkDenied(const nbt::app::Lifecycle &lifecycle, const char *declared, Report &report) {
    char extra[Report::kDetailMax + 1] = "";
    unsigned count = 0;
    for (const char *cap = lifecycle.bridge_caps(); *cap;) {
        const char *end = strchr(cap, ',');
        const size_t length = end ? static_cast<size_t>(end - cap) : strlen(cap);
        if (length && !declares(declared, cap, length)) {
            const size_t used = strlen(extra);
            snprintf(extra + used, sizeof(extra) - used, "%s%.*s", count++ ? "," : "",
                     static_cast<int>(length), cap);
        }
        cap += length + (end ? 1 : 0);
    }
    if (!declares(declared, "diag", 4) && getenv("NBT_DIAG_FD")) {
        const size_t used = strlen(extra);
        snprintf(extra + used, sizeof(extra) - used, "%sdiag channel", count++ ? "," : "");
    }
    if (count) {
        report.set("denied", kFail, "granted %s", extra);
    } else {
        report.set("denied", kPass, "nothing undeclared");
    }
}

void checkFiles(const nbt::app::Lifecycle &lifecycle, Report &report) {
    if (!lifecycle.has_cap("files") || !lifecycle.files_dir()[0]) {
        report.set("files", kSkip, "no files folder");
        return;
    }
    // About 104 KiB: not on the stack.
    std::unique_ptr<nbt::app::FileList> list(new (std::nothrow) nbt::app::FileList());
    if (!list) {
        report.set("files", kFail, "out of memory");
    } else if (!list->load(lifecycle.files_dir(), NULL)) {
        report.set("files", kFail, "cannot list the folder");
    } else {
        report.set("files", kPass, "%u files", static_cast<unsigned>(list->count()));
    }
}

void CarDataProbe::start(uint64_t nowMs, Report &report) {
    started_ = nowMs;
    if (!data_.init()) {
        report.set("cardata", kFail, "not granted");
        done_ = true;
    }
}

void CarDataProbe::poll(uint64_t nowMs, Report &report) {
    if (done_) {
        return;
    }
    for (size_t i = 0; i < sizeof(kCarData) / sizeof(kCarData[0]); ++i) {
        char value[201];
        if (data_.read(kCarData[i], value, sizeof(value), NULL)) {
            nbt::app::log_info("car data %s: %s", kCarData[i], value);
            report.set("cardata", kPass, "%s", strchr(kCarData[i], '.') + 1);
            done_ = true;
            return;
        }
    }
    if (nowMs - started_ >= kCarDataMs) {
        report.set("cardata", kSkip, "no value in 5 s");
        done_ = true;
    }
}

void TouchProbe::onTouch(void *context, const nbt::touch::Event &event) {
    TouchProbe &t = *static_cast<TouchProbe *>(context);
    t.x_ = event.x;
    t.y_ = event.y;
    if (event.phase == nbt::touch::Down) {
        t.active_ = true;
        t.down_ = true;
        t.downX_ = event.x;
    } else if (event.phase == nbt::touch::Up) {
        if (t.active_ && t.down_) {
            t.tapped_ = true;
            t.travel_ = event.x - t.downX_;
        }
        t.active_ = false;
    } else if (event.phase == nbt::touch::Cancel) {
        t.active_ = false;
        t.down_ = false;
    }
}

void TouchProbe::reset() {
    down_ = false;
    tapped_ = false;
    travel_ = 0;
}

void TouchProbe::poll(int fd, int width, int height) {
    width_ = width;
    pointer_.poll(fd, width, height, &TouchProbe::onTouch, this);
}

bool TouchProbe::finish(uint64_t elapsedMs, uint64_t limitMs, int fd, bool back, Report &report) {
    if (fd < 0) {
        report.set("touch", kFail, "not granted");
    } else if (back) {
        report.set("touch", kSkip, "BACK pushed");
    } else if (tapped_) {
        report.set("touch", kPass, "tapped %d,%d", x_, y_);
        tapPassed_ = true;
    } else if (elapsedMs >= limitMs) {
        report.set("touch", kSkip, "no touch in 15 s");
    } else {
        return false;
    }
    return true;
}

bool TouchProbe::finishSwipe(uint64_t elapsedMs, uint64_t limitMs, bool back, Report &report) {
    if (!tapPassed_) {
        report.set("swipe", kSkip, "no touch");
    } else if (back) {
        report.set("swipe", kSkip, "BACK pushed");
    } else if (tapped_ && travel_ >= width_ / 4) {
        report.set("swipe", kPass, "%d px", travel_);
    } else if (elapsedMs >= limitMs) {
        report.set("swipe", kSkip, "no swipe in 15 s");
    } else {
        tapped_ = false; // a tap, or a drag too short or to the left: try again
        return false;
    }
    return true;
}

} // namespace selftest
