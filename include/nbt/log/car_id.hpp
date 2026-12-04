// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LOG_CAR_ID_HPP
#define NBT_LOG_CAR_ID_HPP

/* The car's random id (PROTOCOL.md, "Crash reports"): 32 lowercase hex digits
 * in state/manager/car-id, picked the first time a crash report is written and
 * named in every report, so a phone can tell one car's reports apart from
 * others' without anything about the car itself (it sends a hash, never the
 * id). */

#include "nbt/fs.h"

#include <stddef.h>

namespace nbt {
namespace log {

/* The id into `out`, picked and saved first when there is none or it is
 * damaged; a writer that loses a race reads the winner's. False when there is
 * none to give (the report then leaves it out). */
bool carId(nbt_fs *fs, char out[33]);

/* A report header's last lines into `out` (returned): "NBT Manager: <version>
 * (sequence <n>)" in an application's report, "Firmware: <head unit build>"
 * (nbt/log/head_unit.hpp), then "Car ID: <id>"; each left out when unknown or
 * when it does not fit. */
const char *headerTail(nbt_fs *fs, const char *app, char *out, size_t size);

} // namespace log
} // namespace nbt

#endif
