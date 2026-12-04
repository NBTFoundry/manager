// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_icons.hpp"

#include <string.h>

namespace nbt {
namespace gui {
namespace {

struct Icon {
    const char *id;
    const char *name;
    const lv_image_dsc_t *small, *large;
};

#include "app_icons.inc"

const size_t kIconCount = sizeof(kIcons) / sizeof(kIcons[0]);
static_assert(kIconCount < 255, "icon indices must fit in a byte");

} // namespace

unsigned char appIcon(const char *id) {
    for (size_t i = 0; i < kIconCount; ++i) {
        if (!strcmp(id, kIcons[i].id)) {
            return static_cast<unsigned char>(i + 1);
        }
    }
    return 0;
}

const char *appIconName(unsigned char index) {
    return index && index <= kIconCount ? kIcons[index - 1].name : "";
}

const lv_image_dsc_t *appIconImage(unsigned char index, bool large) {
    if (!index || index > kIconCount) {
        return NULL;
    }
    return large ? kIcons[index - 1].large : kIcons[index - 1].small;
}

} // namespace gui
} // namespace nbt
