// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLATFORM_UNIT_HPP
#define NBT_PLATFORM_UNIT_HPP

namespace nbt {
namespace platform {

/* What differs between the head units, in one place (docs/original-nbt.md).
 * A build is for one unit, chosen by its CPU: x86 is the original NBT, any
 * other NBT Evo, host builds too, so that their tests check Evo's rules. */
struct Unit {
    const char *platform;       // `platform=` of its releases and packages
    unsigned elfMachine;        // e_machine of their programs: EM_ARM, EM_386
    const char *firmwarePrefix; // its builds in nbt_version.txt (docs/head-unit-builds.md)
    const char *hmiRoot;        // iDrive's folder whose Plugins/NbtManager is the plugin
    const char *hmiPartition;   // remounted writable around a plugin write; NULL: writable
    const char *starterCfg;     // iDrive's start-up file the capture shim edits; NULL: no shim
};

extern const Unit kEvo;
extern const Unit kOriginalNbt;

/* This build's unit. */
const Unit &unit();
/* The unit whose releases and packages carry `platform`, or NULL. */
const Unit *unitOf(const char *platform);
#ifndef __QNX__
/* Host tests and tools: act as `unit` from now on. */
void selectUnit(const Unit &unit);
/* Host tools (nbt-verify, nbt-verify-release): a leading `--platform ID`
 * selects that unit and leaves argv; false when ID is no unit's. */
bool selectUnitOption(int &argc, char **&argv);
#endif

} // namespace platform
} // namespace nbt

#endif
