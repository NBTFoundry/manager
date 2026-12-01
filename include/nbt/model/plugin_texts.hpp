// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MODEL_PLUGIN_TEXTS_HPP
#define NBT_MODEL_PLUGIN_TEXTS_HPP

/* The iDrive plugin's text database, NbtManager_ALL_Texts.zip
 * (src/model/plugin_texts.cpp, plugin/README.md): one "<language>.txt" per
 * iDrive language, lines "<id>=<text>" in UTF-8: 100000 the language's name,
 * 1 "App Manager", 2-4 the App shortcut entries. An entry with an application
 * assigned (manager/shortcuts) bears its name, else "App shortcut <n>" in the
 * language. iDrive reads the file when the head unit starts.
 *
 * The release's file is this one with no application assigned (build tool
 * plugin-texts), so the installers' copy and the one the manager writes agree
 * byte for byte. Entries are stored, not deflated (iDrive reads both: BMW's
 * SecurityMenu images), with fixed dates: the same assignments always give
 * the same bytes. */

#include "nbt/manager_settings.h"
#include "nbt/package.h"

#include <stddef.h>

namespace nbt {
namespace model {

static const size_t kPluginTextsMax = 4096;

/* The zip for these assignments ("" for none) in `out`; its size, or 0 when
 * `size` is too small. */
size_t pluginTexts(const char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1], unsigned char *out, size_t size);
/* An application id as an entry's name: words split at '-', '_' and '.',
 * each capitalised ("android-auto" -> "Android Auto"). */
void pluginTextsName(const char *app, char *out, size_t size);

} // namespace model
} // namespace nbt

#endif
