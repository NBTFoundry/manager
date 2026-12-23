// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TARGET_H
#define NBT_TARGET_H
/* A target must positively identify the unit's system (QNX 6.5; Linux 3.12 on
 * EntryNav2) and the processor this build is for (`cpu` 1): ARMv7 on NBT Evo and
 * EntryNav2, x86 on the original NBT. */
int nbt_target_compatible(const char *system, const char *release, int cpu);
#endif
