// SPDX-License-Identifier: MPL-2.0
// iDrive taking its screen back, in one log line (nbt/gui/focus_loss.hpp).
#include "nbt/gui/focus_loss.hpp"

#include "nbt/gui/phone_wake.hpp"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

// The text after `"<key>":"` up to the next quote, cut to `size` - 1 bytes.
void stringField(const char *json, const char *key, char *out, size_t size) {
    char pattern[24];
    out[0] = 0;
    const int n = snprintf(pattern, sizeof(pattern), "\"%s\":\"", key);
    const char *p =
        n > 0 && static_cast<size_t>(n) < sizeof(pattern) ? strstr(json, pattern) : NULL;
    if (!p) {
        return;
    }
    p += n;
    size_t used = 0;
    for (; *p && *p != '"' && used + 1 < size; ++p) {
        out[used++] = *p < 32 || *p > 126 ? '?' : *p;
    }
    out[used] = 0;
}

// `"appType":"<n>"` or `"appType":<n>`, at most six digits.
int intField(const char *json, const char *key) {
    char pattern[24];
    const int n = snprintf(pattern, sizeof(pattern), "\"%s\":", key);
    const char *p =
        n > 0 && static_cast<size_t>(n) < sizeof(pattern) ? strstr(json, pattern) : NULL;
    if (!p) {
        return -1;
    }
    p += n;
    const bool quoted = *p == '"';
    p += quoted ? 1 : 0;
    int value = 0;
    unsigned digits = 0;
    for (; *p >= '0' && *p <= '9' && digits < 7; ++p, ++digits) {
        value = value * 10 + (*p - '0');
    }
    const bool closed = quoted ? *p == '"' : (*p == ',' || *p == '}');
    return digits && digits <= 6 && closed ? value : -1;
}

// Seconds with tenths: "312.4".
void seconds(uint64_t ms, char *out, size_t size) {
    snprintf(out, size, "%llu.%u", static_cast<unsigned long long>(ms / 1000u),
             static_cast<unsigned>(ms % 1000u / 100u));
}

void append(char *out, size_t size, size_t &used, const char *format, ...)
    __attribute__((format(printf, 4, 5)));
void append(char *out, size_t size, size_t &used, const char *format, ...) {
    if (used + 1 >= size) {
        return;
    }
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(out + used, size - used, format, args);
    va_end(args);
    if (n >= 0) {
        const size_t written = static_cast<size_t>(n);
        used = written >= size - used ? size - 1 : used + written;
    }
}

} // namespace

bool screenInfoRead(const char *json, ScreenInfo &out) {
    memset(&out, 0, sizeof(out));
    out.context = out.appType = -1;
    if (!json || !phoneContextRead(json, out.context)) {
        out.context = -1;
        return false;
    }
    stringField(json, "widgetType", out.widget, sizeof(out.widget));
    stringField(json, "menuTitle", out.title, sizeof(out.title));
    out.appType = intField(json, "appType");
    return true;
}

void FocusLoss::observe(int context, bool keysKnown, uint64_t keyMs, uint64_t mediaMs) {
    if (focused_ && context >= 0) {
        held_ = context;
        heldSeen_ = true;
    }
    keysKnown_ = keysKnown;
    // The shim's ring is read at the polls: a key read after the loss may
    // still have come before it; one after it took nothing.
    if (!pending_ || (keyMs > keyMs_ && keyMs <= lostMs_)) {
        keyMs_ = keyMs;
    }
    if (!pending_ || (mediaMs > mediaMs_ && mediaMs <= lostMs_)) {
        mediaMs_ = mediaMs;
    }
}

void FocusLoss::gained(uint64_t now) {
    if (pending_) {
        regainedMs_ = regainedMs_ ? regainedMs_ : now;
    } else if (!focused_) {
        gainedMs_ = now;
        heldSeen_ = false;
    }
    focused_ = true;
}

void FocusLoss::lost(uint64_t now, const char *who, const FocusLossCar &car) {
    const bool was = focused_;
    focused_ = false;
    if (!was || pending_ || !who || !who[0]) {
        return; // the first loss is the one told
    }
    if (releasedMs_ && now >= releasedMs_ && now - releasedMs_ <= kFocusLossOursMs) {
        return; // the plugin let go itself
    }
    pending_ = true;
    lostMs_ = now;
    regainedMs_ = 0;
    from_ = held_;
    fromSeen_ = heldSeen_;
    snprintf(who_, sizeof(who_), "%s", who);
    car_ = car;
}

void FocusLoss::forget() {
    focused_ = false;
}

void FocusLoss::parent(uint64_t now) {
    if (pending_ && now >= lostMs_ && now - lostMs_ <= kFocusLossBackMs) {
        pending_ = false; // BACK: iDrive popped to the parent, the hold goes on
    }
}

void FocusLoss::released(uint64_t now) {
    releasedMs_ = now ? now : 1u;
}

bool FocusLoss::keyBefore(uint64_t ms, uint64_t within) const {
    return ms && ms <= lostMs_ && lostMs_ - ms <= within;
}

bool FocusLoss::poll(uint64_t now, const char *need, const ScreenInfo &shown, char *out,
                     size_t size) {
    if (!pending_ || now < lostMs_ || now - lostMs_ < kFocusLossWaitMs || !out || !size) {
        return false;
    }
    pending_ = false;
    if (loggedMs_ && now >= loggedMs_ && now - loggedMs_ < kFocusLossGapMs) {
        ++skipped_;
        return false;
    }
    loggedMs_ = now;
    char held[24], age[24];
    size_t used = 0;
    out[0] = 0;
    const char *cause = need                                 ? "car: "
                        : !keysKnown_                        ? "unknown"
                        : keyBefore(keyMs_, kFocusLossKeyMs) ? "driver key"
                                                             : "unasked";
    seconds(lostMs_ >= gainedMs_ ? lostMs_ - gainedMs_ : 0, held, sizeof(held));
    append(out, size, used, "focus lost (%s%s): %s held %s s; screen ", cause, need ? need : "",
           who_, held);
    if (fromSeen_) {
        append(out, size, used, "%d -> ", from_);
    } else {
        append(out, size, used, "? -> ");
    }
    if (shown.context >= 0) {
        append(out, size, used, "%d", shown.context);
    } else {
        append(out, size, used, "?");
    }
    if (shown.widget[0]) {
        append(out, size, used, " %s", shown.widget);
    }
    if (shown.appType >= 0) {
        append(out, size, used, " app %d", shown.appType);
    }
    if (shown.title[0]) {
        append(out, size, used, " \"%s\"", shown.title);
    }
    if (car_.speedKnown) {
        seconds(car_.speedMs <= lostMs_ ? lostMs_ - car_.speedMs : 0, age, sizeof(age));
        append(out, size, used, "; speed %u (%s s old)", car_.speed, age);
    } else {
        append(out, size, used, "; speed unknown");
    }
    if (!keysKnown_) {
        append(out, size, used, "; keys unknown");
    } else if (keyMs_ && keyMs_ <= lostMs_) {
        seconds(lostMs_ - keyMs_, age, sizeof(age));
        append(out, size, used, "; last key %s s before", age);
    } else {
        append(out, size, used, "; no key");
    }
    if (keysKnown_ && keyBefore(mediaMs_, 2000u)) {
        seconds(lostMs_ - mediaMs_, age, sizeof(age));
        append(out, size, used, "; BT media %s s before", age);
    }
    if (regainedMs_) {
        seconds(regainedMs_ >= lostMs_ ? regainedMs_ - lostMs_ : 0, age, sizeof(age));
        append(out, size, used, "; held again after %s s", age);
    }
    if (skipped_) {
        append(out, size, used, "; %u more not logged", skipped_);
        skipped_ = 0;
    }
    return true;
}

} // namespace gui
} // namespace nbt
