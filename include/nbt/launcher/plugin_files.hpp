// SPDX-License-Identifier: MPL-2.0
/* The iDrive plugin's files as this car wants them (src/launcher/setup_refresh.cpp):
 * the text database named after the App shortcuts (nbt/model/plugin_texts.hpp)
 * and NbtManager.xml with App Manager in the main menu
 * (nbt/model/main_menu.hpp), each the release's own (size 0) until the driver
 * applied it; and whether the live plugin already matches them. */
#ifndef NBT_LAUNCHER_PLUGIN_FILES_HPP
#define NBT_LAUNCHER_PLUGIN_FILES_HPP

#include "nbt/fs.h"
#include "nbt/model/main_menu.hpp"
#include "nbt/model/plugin_texts.hpp"
#include "nbt/release.h"

#include <stddef.h>

namespace nbt {
namespace launcher {

struct PluginFiles {
    unsigned char texts[model::kPluginTextsMax];
    size_t textsSize;
    unsigned char release[model::kPluginXmlMax]; // the release's NbtManager.xml, as read
    unsigned char xml[model::kPluginXmlMax];
    size_t xmlSize;
};

/* Fills `files` from the applied settings and the verified release. */
void pluginFilesRead(nbt_fs *fs, int releaseFd, const nbt_release &release, PluginFiles &files);
/* Every live file matches (the own ones as set) and no replaced folder is left
 * behind (iDrive could take a leftover for a second plugin). */
bool pluginFilesCurrent(const char *hmiRoot, const nbt_release &release, const PluginFiles &files);

} // namespace launcher
} // namespace nbt

#endif
