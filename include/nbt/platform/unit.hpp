// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLATFORM_UNIT_HPP
#define NBT_PLATFORM_UNIT_HPP

#include <stdint.h>

namespace nbt {
namespace platform {

/* What composes the unit's screen, so how the manager's window is made. */
enum Screen {
    kQnxScreen, // a QNX Screen window that LayerManager places
    kWal,       // NVIDIA OpenKODE/WAL (docs/original-nbt.md)
    kWayland    // a Wayland surface that LayerManager places (src/display/screen_wayland.cpp)
};

/* How the unit's MOST service is reached (nbt/most/dsi_client.hpp). */
enum MostClient {
    kDsiClasses,   // BMW's C++ classes (CDSIClient)
    kDsiFunctions, // its C functions (DSIClientInit): the original NBT, nbt/most/dsi_functions.hpp
    kVmost         // vmostd's client library: EntryNav2, nbt/most/vmost.hpp
};

/* What differs between the head units, in one place (docs/original-nbt.md,
 * docs/entrynav2.md). A build is for one unit: NBT_ENTRYNAV2 names EntryNav2, an
 * x86 QNX build is the original NBT, any other NBT Evo, host builds too, so
 * that their tests check Evo's rules. */
struct Unit {
    const char *platform; // `platform=` of its releases and packages
    unsigned elfMachine;  // e_machine of their programs: EM_ARM, EM_386
    uint32_t elfFlags;    // e_flags bits its own programs carry (hard-float ARM)
    /* Another unit's `platform=` whose packages run here too when nbt-runner runs them
     * (capability runner: no system call or library of that unit in them); NULL: none. */
    const char *alsoPlatform;
    const char *system; // uname's sysname, and what its release starts with
    const char *systemRelease;
    /* The file naming its software's build, and how those names start
     * (docs/head-unit-builds.md); "": digits alone. */
    const char *firmwareFile;
    const char *firmwarePrefix;
    const char *hmiRoot;      // iDrive's folder whose Plugins/NbtManager is the plugin
    const char *hmiPartition; // remounted writable around a plugin write; NULL: writable
    const char *starterCfg;   // iDrive's start-up file the capture shim edits; NULL: no shim
    Screen screen;
    const char *filesRoot; // the applications' files folders (nbt/storage/files_root.hpp)
    /* The library mostClient names (MOST: controller; by DSI also car data and the Wi-Fi
     * Direct group), the paths tried in order, NULL-terminated. */
    const char *const *mostLibraries;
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
    /* Else the hostapd configuration of that access point, which iDrive's Wi-Fi service
     * writes when it starts (docs/entrynav2.md); NULL: none. */
    const char *apConfig;
    /* The manager reaches a phone on the car's USB (docs/phone-access.md). */
    bool usbPhones;
    MostClient mostClient;
    /* DSYSMOSTServer, the controller's way to the manager (docs/controller-input.md): the
     * role it is reached by and the minor version asked for (major 4). */
    const char *mostRole;
    int mostMinor;
    /* On the unit's disk and there before the manager is: its temporary files
     * (nbt_fs_private_temp). */
    const char *tempFolder;
    /* `LayerManagerControl get surface <id>` may be asked. EntryNav2: never, about a window
     * that is closing it ends the compositor and iDrive with it (docs/entrynav2.md). */
    bool surfaceAskable;
    /* LayerManager's tool; NULL: the unit has none, the launcher's --screen-check reads
     * WalServer's windows (nbt/display/screen_check.hpp). */
    const char *layerControl;
    /* iDrive tells which of its screens shows (hmi.graphicalContext). */
    bool tellsScreen;
    /* iDrive refuses a focus event after ten uses until it restarts: the plugin declares and
     * takes them in turns (plugin/focus_events.hpp). */
    bool focusWearsOut;
    /* iDrive, held on the entry's state, does not take a MENU now and then (1 in 12, the
     * simulator): the manager leaves by itself. */
    bool missesMenu;
};

extern const Unit kEvo;
extern const Unit kOriginalNbt;
extern const Unit kEntryNav2;

/* This build's unit. */
const Unit &unit();
/* The capture shim keeps the controller from iDrive while the manager is shown; without it iDrive
 * moves too, so the manager never shows itself over iDrive's screen without holding it. */
inline bool keysReachIdrive() {
    return !unit().starterCfg;
}
/* The interface of the car's access point: uap0, on EntryNav2 wlan0. */
inline const char *accessPoint() {
    return unit().phoneGroup ? unit().phoneWifiAlso : unit().phoneWifi;
}
/* The unit whose releases and packages carry `platform`, or NULL. */
const Unit *unitOf(const char *platform);
#if !defined(__QNX__) && !defined(NBT_ENTRYNAV2)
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
