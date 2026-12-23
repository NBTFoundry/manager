// SPDX-License-Identifier: MPL-2.0
/* The panel's layer as LayerManagerControl prints it, for the phone wake's
 * display probe (plugin/phone_display.cpp; nbt/gui/phone_wake.hpp). */
#include "nbt/gui/phone_wake.hpp"
#include "nbt/platform/build.hpp"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
        if (id == NBT_HMI_SURFACE) {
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
    return iDrive ? count : -2;
}

int phoneDrain(int fd, char *out, size_t size, size_t &used) {
    while (used + 1 < size) {
        const ssize_t n = read(fd, out + used, size - 1 - used);
        if (n > 0) {
            used += static_cast<size_t>(n);
            out[used] = 0;
        } else if (n == 0) {
            return 1;
        } else if (errno != EINTR) {
            return errno == EAGAIN ? 0 : -1;
        }
    }
    return -1;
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

#if NBT_WAL_CODE
int phoneScreenCheck(const char *output, unsigned *window) {
    *window = 0;
    if (!output) {
        return -1;
    }
    if (!strcmp(output, "SCREEN free\n")) {
        return 1;
    }
    const char busy[] = "SCREEN busy 0x";
    const size_t length = sizeof(busy) - 1;
    if (strncmp(output, busy, length) || !isxdigit(static_cast<unsigned char>(output[length]))) {
        return -1;
    }
    char *end = NULL;
    errno = 0;
    const unsigned long id = strtoul(output + length, &end, 16);
    if (errno || id > 0xffffffffUL || strcmp(end, "\n")) {
        return -1;
    }
    *window = static_cast<unsigned>(id);
    return 0;
}
#endif

} // namespace gui
} // namespace nbt
