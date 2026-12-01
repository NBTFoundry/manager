// SPDX-License-Identifier: MPL-2.0
/* An application id as an App shortcut entry's name (nbt/model/plugin_texts.hpp),
 * apart from the database code: the GUI uses it without zlib. */
#include "nbt/model/plugin_texts.hpp"

namespace nbt {
namespace model {

void pluginTextsName(const char *app, char *out, size_t size) {
    size_t n = 0;
    bool start = true;
    for (const char *c = app; *c && n + 1 < size; ++c) {
        if (*c == '-' || *c == '_' || *c == '.') {
            out[n++] = ' ';
            start = true;
            continue;
        }
        out[n++] = start && *c >= 'a' && *c <= 'z' ? static_cast<char>(*c - 'a' + 'A') : *c;
        start = false;
    }
    if (size) {
        out[n] = 0;
    }
}

} // namespace model
} // namespace nbt
