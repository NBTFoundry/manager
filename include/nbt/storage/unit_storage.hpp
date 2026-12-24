// SPDX-License-Identifier: MPL-2.0
/* EntryNav2: NBT Manager's files are in /var/local/data/nbt-manager, on the
 * unit's data partition, which iDrive mounts noexec. An empty folder,
 * /var/opt/nbt-manager, is on the system partition; the files are mounted there
 * with programs allowed, so that every path of the manager and its applications
 * is the other units'. For the same reason /dev/shmem names the memory folder.
 * The other units need none of it. STL-free: the plugin has it too. */
#ifndef NBT_STORAGE_UNIT_STORAGE_HPP
#define NBT_STORAGE_UNIT_STORAGE_HPP

namespace nbt {
namespace storage {

/* Each time iDrive starts, by the plugin. NULL: the files are in place, mounted
 * now or before; else what failed, with errno. */
const char *openUnitStorage();
/* The same for an installation, the system partition being writable: makes the two
 * folders first and forgets the plugin's failed starts. */
const char *createUnitStorage();

/* The plugin's own guard: iDrive starts it again and again if it ends iDrive.
 * After three starts in a row that iDrive did not survive for kStartProvenMs, the
 * next one goes without the plugin's work, then one more is tried, so every other
 * start of iDrive is safe. A start after the unit itself restarted counts half:
 * the ignition switched off within two minutes looks the same (three short uses
 * in a row went without the manager, 0.54.1), but iDrive's watchdog may restart
 * the unit too, so those still count: the seventh goes without. */
bool pluginStartAllowed();
/* The count after a start, from the one before it; `allowed` as above. */
static const int kStartsMax = 6;
inline int pluginStartCount(int before, bool sameBoot, bool &allowed) {
    const int failed = before - (!sameBoot && before > 0 ? 1 : 0);
    allowed = failed < kStartsMax;
    return allowed ? failed + 2 : kStartsMax - 1;
}
/* iDrive runs on, or stopped by itself: forget the failed starts. */
void pluginStartProven();
static const unsigned kStartProvenMs = 120000; // systemd's watchdog over iDrive: 75 s

} // namespace storage
} // namespace nbt

#endif
