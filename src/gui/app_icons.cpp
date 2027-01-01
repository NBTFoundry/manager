// SPDX-License-Identifier: MPL-2.0
#include "app_icon_picture.hpp"

#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/file_work.hpp"
#include "nbt/storage/presentation.hpp"
#include "nbt/util.h"
#include <new>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <type_traits>
namespace nbt {
namespace gui {
namespace {
const unsigned kCount = NBT_APP_LIST_MAX + 1;
typedef std::shared_ptr<nbt_fs> Root;
// What the file thread reads (file_work.hpp): an application's record and name, its picture,
// and the presentation of a package asked about.
struct RecordJob : FileJob {
    void run() {
        ok = storage::presentationDigest(root.get(), id, hash);
        if (ok && !(known && !memcmp(hash, knownHash, 32))) {
            storage::installedName(root.get(), id, name);
        }
    }
    Root root;
    char id[49];
    unsigned char hash[32], knownHash[32];
    char name[65] = "";
    bool known = false, ok = false;
    unsigned turn = 0;
};
struct PictureJob : FileJob {
    void run() {
        storage::installedIcon(root.get(), id, png);
    }
    Root root;
    char id[49];
    std::vector<uint8_t> png;
};
struct ReviewJob : FileJob {
    void run() {
        ok = storage::loadPresentation(root.get(), hash, presentation);
    }
    Root root;
    unsigned char hash[32];
    package::Presentation presentation;
    bool ok = false;
};
// Posted, and waited for a moment: false when the disk is slower than that.
bool ask(const FileJobRef &job) {
    filePost(job);
    return fileWait(job);
}
struct Icon {
    char id[49], name[65];
    unsigned char hash[32];
    bool loaded, pending, decoded; // pending: its picture is decoded when first shown
    bool late;                     // drawn without its picture, which is still being read
    unsigned checked;              // the `turn` its record was read in
    unsigned char *pixels;         // the three sizes, taken at the first icon decoded here and kept
    lv_image_dsc_t images[3];
    FileJobRef record, picture; // under way
};
/* Made once and never freed: nothing to run before main() or at the end. */
struct State {
    Icon icons[kCount];
    Root root;
    FileJobRef review;
};
State &state() {
    static std::aligned_storage<sizeof(State), alignof(State)>::type storage;
    static State *const made = new (&storage) State();
    return *made;
}
bool ready;
unsigned used, turn, serial;
// Everything but its memory, which the next icon here uses.
void clear(Icon &icon) {
    unsigned char *pixels = icon.pixels;
    icon = Icon();
    icon.pixels = pixels;
}
void decodeRead(Icon &icon) {
    icon.pending = false;
    icon.decoded =
        iconPicture(static_cast<const PictureJob &>(*icon.picture).png, icon.pixels, icon.images);
    icon.picture.reset();
    icon.late = false;
}
const Icon *shown(unsigned char index) {
    if (!index || index > kCount) {
        return NULL;
    }
    Icon &icon = state().icons[index - 1];
    if (icon.pending && !icon.picture) {
        PictureJob *job = new (std::nothrow) PictureJob();
        if (!job) {
            return NULL;
        }
        icon.picture.reset(job);
        job->root = state().root;
        memcpy(job->id, icon.id, sizeof(job->id));
        (void)ask(icon.picture);
    }
    if (fileDone(icon.picture)) {
        decodeRead(icon);
    }
    icon.late = icon.pending;
    return icon.decoded ? &icon : NULL; // late: the one before it, if any
}
// The record read: the icon's name, and whether its picture is another one now.
void takeRecord(Icon &icon) {
    const RecordJob &job = static_cast<const RecordJob &>(*icon.record);
    if (job.ok && (!icon.loaded || memcmp(icon.hash, job.hash, 32))) {
        static_assert(sizeof(icon.name) == sizeof(job.name) && sizeof(icon.id) < 65, "names fit");
        memcpy(icon.name, job.name, sizeof(icon.name));
        if (!icon.name[0]) {
            memcpy(icon.name, icon.id, sizeof(icon.id));
        }
        memcpy(icon.hash, job.hash, 32);
        icon.pending = icon.loaded = true;
        icon.picture.reset();
    } else if (!job.ok) {
        icon.loaded = false;
    }
    icon.checked = job.turn;
    icon.record.reset();
}
unsigned slotFor(const char *id) {
    unsigned slot = 0;
    while (slot < used && strcmp(state().icons[slot].id, id)) {
        ++slot;
    }
    if (slot < used) {
        return slot;
    }
    if (used < kCount - 1) {
        ++used;
    } else { // the one not asked for the longest: not in the list any more
        slot = 0;
        for (unsigned i = 1; i < used; ++i) {
            slot = state().icons[i].checked < state().icons[slot].checked ? i : slot;
        }
        clear(state().icons[slot]);
    }
    snprintf(state().icons[slot].id, sizeof(state().icons[slot].id), "%s", id);
    return slot;
}
void initializeDecoder() {
    // app names are requested while building the first view, before the renderer binds a display.
    lv_init();
}
} // namespace
void appIconsStart(const char *path) {
    used = 0;
    turn = 1;
    for (unsigned i = 0; i < kCount; ++i) {
        clear(state().icons[i]);
    }
    state().review.reset();
    state().root.reset(new (std::nothrow) nbt_fs());
    ready = state().root && path && !nbt_fs_init(state().root.get(), path, NULL, 0);
    initializeDecoder();
}
void appIconsRefresh() {
    ++turn;
}
void appIconsPrepare() {
    for (unsigned i = 0; i < used; ++i) {
        if (state().icons[i].pending) {
            (void)shown(static_cast<unsigned char>(i + 1));
            return;
        }
    }
}
unsigned appIconsSerial() {
    for (unsigned i = 0; i < used; ++i) {
        if (state().icons[i].late && fileDone(state().icons[i].picture)) {
            state().icons[i].late = false;
            ++serial;
        }
    }
    return serial;
}
bool appIconsReading() {
    for (unsigned i = 0; i < used; ++i) {
        if (state().icons[i].record && !state().icons[i].loaded &&
            !fileDone(state().icons[i].record)) {
            return true;
        }
    }
    return false;
}
unsigned char appIcon(const char *id) {
    if (!ready || !nbt_token_valid(id, 48, 0)) {
        return 0;
    }
    const unsigned slot = slotFor(id);
    Icon &icon = state().icons[slot];
    if (!icon.record && icon.checked != turn) {
        RecordJob *job = new (std::nothrow) RecordJob();
        if (!job) {
            return 0;
        }
        icon.record.reset(job);
        job->root = state().root;
        snprintf(job->id, sizeof(job->id), "%s", id);
        memcpy(job->knownHash, icon.hash, 32);
        job->known = icon.loaded;
        job->turn = turn;
        (void)ask(icon.record);
    }
    if (fileDone(icon.record)) {
        takeRecord(icon);
    }
    return icon.loaded ? static_cast<unsigned char>(slot + 1) : 0;
}
unsigned char reviewIcon(const char *digest) {
    unsigned char hash[32];
    if (!ready || !digest || strlen(digest) != 64 || nbt_hex_decode(digest, hash, 32)) {
        return 0;
    }
    Icon &icon = state().icons[kCount - 1];
    if (icon.loaded && !memcmp(icon.hash, hash, 32)) {
        return static_cast<unsigned char>(kCount);
    }
    if (!state().review || memcmp(static_cast<const ReviewJob &>(*state().review).hash, hash, 32)) {
        ReviewJob *job = new (std::nothrow) ReviewJob();
        if (!job) {
            return 0;
        }
        state().review.reset(job);
        job->root = state().root;
        memcpy(job->hash, hash, 32);
        (void)ask(state().review);
    }
    if (!fileDone(state().review)) {
        return 0;
    }
    const FileJobRef read = state().review;
    state().review.reset(); // not there: read again at the next look
    const ReviewJob &job = static_cast<const ReviewJob &>(*read);
    if (!job.ok) {
        return 0;
    }
    icon.id[0] = 0;
    snprintf(icon.name, sizeof(icon.name), "%s", job.presentation.name);
    icon.pending = false;
    icon.decoded = iconPicture(job.presentation.icon, icon.pixels, icon.images);
    memcpy(icon.hash, hash, 32);
    icon.loaded = true;
    return static_cast<unsigned char>(kCount);
}
const char *appIconName(unsigned char index) {
    return index && index <= kCount ? state().icons[index - 1].name : "";
}
const char *appDisplayName(const char *id) {
    if (!id || !id[0]) {
        return "";
    }
    if (!strcmp(id, "manager")) {
        return "NBT Manager";
    }
    const char *name = appIconName(appIcon(id));
    return name && name[0] ? name : id;
}
const lv_image_dsc_t *appIconImage(unsigned char index, bool large) {
    const Icon *icon = shown(index);
    return icon ? &icon->images[large ? 1 : 0] : NULL;
}
const lv_image_dsc_t *appIconPreview(unsigned char index) {
    const Icon *icon = shown(index);
    return icon ? &icon->images[2] : NULL;
}
} // namespace gui
} // namespace nbt
