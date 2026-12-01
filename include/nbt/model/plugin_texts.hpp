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
 * Written as the release's file is (plugin/make_resources.py, Python's
 * zipfile): deflated entries, fixed dates, the same layout. With none
 * assigned the result equals the release's file (tests/test_plugin_resources.py);
 * the manager writes its own only once names are applied, and checks it with
 * pluginTextsValid before it goes in iDrive's folder. */

#include "nbt/manager_settings.h"
#include "nbt/package.h"

#include <stddef.h>

namespace nbt {
namespace model {

static const size_t kPluginTextsMax = 4096;

/* The zip for these assignments ("" for none) in `out`; its size, or 0 when
 * `size` is too small. */
size_t pluginTexts(const char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1], unsigned char *out, size_t size);
/* A text database as pluginTexts writes it: the end record, every language's
 * entry in the directory and its local header, deflated data that inflates to
 * its size and checksum, lines "<id>=<text>". */
bool pluginTextsValid(const unsigned char *data, size_t size);
/* An application id as an entry's name: words split at '-', '_' and '.',
 * each capitalised ("android-auto" -> "Android Auto"). */
void pluginTextsName(const char *app, char *out, size_t size);

} // namespace model
} // namespace nbt

#endif
