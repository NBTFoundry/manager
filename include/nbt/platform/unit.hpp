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
    /* The manager's window: a QNX Screen window that LayerManager places. False: none yet
     * (NVIDIA OpenKODE/WAL, docs/original-nbt.md): the GUI runs without one. */
    bool qnxScreen;
    /* BMW's DSI client library (MOST: controller, car data, Wi-Fi Direct group), the paths
     * tried in order, NULL-terminated; empty: no MOST yet, every MOST feature off. */
    const char *const *dsiLibraries;
    /* The car's Wi-Fi a phone joins for the manager (docs/phone-access.md): the GUI's
     * SESSION, the worker's and the door's first listener. */
    const char *phoneWifi;
    /* Their second listener, NULL: none (NBT Evo: the CarPlay hotspot uap0). */
    const char *phoneWifiAlso;
    /* phoneWifi is a Wi-Fi Direct group the manager brings up over MOST (NBT Evo);
     * false: the car's own access point, which only iDrive switches on. */
    bool phoneGroup;
    /* The unit's tool that reads its access point's name and passphrase (Marvell's
     * uaputl, docs/original-nbt.md); NULL: none. */
    const char *apTool;
    /* dsiLibraries is driven through BMW's C functions (DSIClientInit, libsys_dsi_base),
     * not its C++ classes (CDSIClient), whose library needs another C++ runtime than ours
     * (the original NBT); nbt/most/dsi_functions.hpp. */
    bool dsiFunctions;
    /* DSYSMOSTServer, the controller's way to the manager (docs/controller-input.md): the
     * role it is reached by and the minor version asked for (major 4). */
    const char *mostRole;
    int mostMinor;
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
#ifdef NBT_TESTING
/* Test builds of the manager's programs: NBT_TEST_PLATFORM=ID acts as that unit;
 * false when ID is no unit's. */
bool selectUnitFromEnvironment();
#endif

} // namespace platform
} // namespace nbt

#endif
