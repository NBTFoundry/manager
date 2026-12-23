// SPDX-License-Identifier: MPL-2.0
/* EntryNav2: NBT Manager's files are in /var/local/data/nbt-manager, on the
 * unit's data partition, which iDrive mounts noexec. The installer leaves an
 * empty folder /var/opt/nbt-manager on the system partition; each time iDrive
 * starts, the plugin mounts the files there with programs allowed, so that
 * every path of the manager and its applications is the other units'. */
#ifndef NBT_PLUGIN_UNIT_STORAGE_HPP
#define NBT_PLUGIN_UNIT_STORAGE_HPP

namespace nbt {
namespace plugin {

/* True when the files are in place: mounted now or before, or the unit needs
 * no mount. Blocks for no longer than two mount() calls. */
bool openStorage();

} // namespace plugin
} // namespace nbt

#endif
