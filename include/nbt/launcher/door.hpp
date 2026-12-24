// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LAUNCHER_DOOR_HPP
#define NBT_LAUNCHER_DOOR_HPP
#include "nbt/fs.h"
#include <stdio.h>
namespace nbt {
namespace launcher {
/* Boot-time jobs the iDrive plugin starts, each with the known-good worker
 * (the active slot, or the previous one while an update is pending) under the
 * manager operation lock, without opening the GUI. */
/* --door: the phone's boot-time listener; returns once the worker is ready. */
int startDoor(nbt_fs *fs);
/* --autostart: starts the applications set to start with the car (the
 * worker's --autostart); returns when that dispatch has ended, at most 15 s. */
int runAutostart(nbt_fs *fs);
/* App shortcut `slot` pressed in iDrive (worker/shortcut_dispatch.hpp): the
 * known-good worker's --shortcut<slot>, under the manager operation lock;
 * while a manager session holds it, that session's worker gets the press. */
int runShortcut(nbt_fs *fs, unsigned slot);
/* --return-app: the manager the phone opened over an application of ours has
 * closed (gui::kReturnAppPath names it): that application's host is asked to
 * show it again, as an App shortcut does. No worker, no lock. */
int returnApp(nbt_fs *fs);
/* --stop-all: applications, their services, an open manager and the door are
 * asked to end; returns once none runs (STOP_ALL OK), at most 12 s. The
 * installer's removal runs it before it takes the files away. */
int stopAll(nbt_fs *fs, FILE *out);
} // namespace launcher
} // namespace nbt
#endif
