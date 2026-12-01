// SPDX-License-Identifier: MPL-2.0
/* The panel's layer as LayerManagerControl prints it, for the phone wake's
 * display probe (plugin/phone_display.cpp; nbt/gui/phone_wake.hpp). */
#include "nbt/gui/phone_wake.hpp"

#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace gui {

int phoneRenderOthers(const char *output, int *others, int max) {
    const char *p = output ? strstr(output, "surface render order:") : NULL;
    if (!p) {
        return -1;
    }
    p += 21;
    bool iDrive = false;
    int count = 0;
    while (*p && *p != '\n') {
        p += strspn(p, " ,\t\r");
        char *end = NULL;
        const long id = strtol(p, &end, 10);
        if (end == p) {
            break;
        }
        if (id == 256) {
            iDrive = true;
        } else if (id <= 0 || count == max) {
            return -1;
        } else {
            others[count++] = static_cast<int>(id);
        }
        p = end;
        while (*p && *p != ',' && *p != '\n') {
            ++p;
        }
    }
    return iDrive ? count : -1;
}

bool phoneSurfaceHidden(const char *output) {
    const char *v = output ? strstr(output, "visibility:") : NULL;
    if (!v) {
        return false;
    }
    v += 11;
    v += strspn(v, " \t");
    return v[0] == '0' && (v[1] < '0' || v[1] > '9');
}

} // namespace gui
} // namespace nbt
