// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_PHONE_WAKE_HPP
#define NBT_GUI_PHONE_WAKE_HPP

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
namespace nbt {
namespace gui {
static const char kPhoneWakePath[] = "/dev/shmem/nbt-manager.wake";
static const char kDoorLivePath[] = "/dev/shmem/nbt-manager.door";
/* Marks that this boot's automatic application starts were asked for. */
static const char kAutostartBootPath[] = "/dev/shmem/nbt-manager.autostart";
/* Set by `--autostart` when an open manager session holds the manager
 * operation lock: that session's worker starts the applications instead
 * (dev122: the manager opened before the boot's automatic starts, which then
 * gave up). */
static const char kAutostartHandoverPath[] = "/dev/shmem/nbt-manager.autostart-pending";
enum PhoneWakeState { WakeOpening, WakeOpen, WakeBusy, WakeMoving, WakeOff };
struct PhoneWake {
    char id[33];
    uint64_t when;
    PhoneWakeState state;
};
/* A record shared by the plugin and the manager: a private regular file of
 * this user with one name, opened without following links (created when
 * `writing`); -1 for anything else. */
int privateRecordOpen(const char *path, bool writing);
/* The door's start budget (kDoorStartsPath): the plugin claims one of three
 * before each `--door`; the launcher gives it back when the manager operation
 * lock is only busy (an open manager, the automatic starts), which is no
 * failure of the door (manager 0.18.6: three claims spent while the manager
 * was open right after boot left phones without a door until the next boot). */
static const char kDoorStartsPath[] = "/dev/shmem/nbt-manager.door-starts";
bool phoneDoorClaim(const char *path);
bool phoneDoorGiveBack(const char *path);
/* kDoorStartsPath (tests: NBT_TEST_DOOR_STARTS). */
const char *doorStartsPath();
/* The application of ours the phone's manager opened over (its id, no
 * newline): written by the plugin once the manager closed, read by the
 * launcher's `--return-app`, which asks it to come back (tests:
 * NBT_TEST_RETURN_APP). */
static const char kReturnAppPath[] = "/dev/shmem/nbt-manager.return-app";
inline const char *returnAppPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_RETURN_APP");
    if (path) {
        return path;
    }
#endif
    return kReturnAppPath;
}
/* True once per boot: /dev/shmem starts empty after a reboot, but keeps the
 * record across iDrive restarts. */
bool bootOnceClaim(const char *path);
bool phoneDoorReset(const char *path);
/* A one-byte flag record: set writes `value` ('1' to '9'); take gives it once
 * after a set (and writes "0"), else 0. */
bool flagRecordSet(const char *path, char value = '1');
char flagRecordTakeValue(const char *path);
inline bool flagRecordTake(const char *path) {
    return flagRecordTakeValue(path) == '1';
}
/* A paired phone asked for the self test (its phone page's button): the open
 * manager's screen starts it (selftest_ui.hpp). */
static const char kSelfTestStartPath[] = "/dev/shmem/nbt-manager.selftest-start";
/* kSelfTestStartPath (tests: NBT_TEST_SELFTEST_START). */
const char *selfTestStartPath();
/* The phone read that its approved NBT Manager update starts: the worker says so,
 * the GUI then ends for it without waiting longer (restart_ui.hpp). */
static const char kUpdateToldPath[] = "/dev/shmem/nbt-manager.update-told";
inline const char *updateToldPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_UPDATE_TOLD");
    if (path) {
        return path;
    }
#endif
    return kUpdateToldPath;
}
/* kAutostartHandoverPath (tests: NBT_TEST_AUTOSTART_HANDOVER). */
const char *autostartHandoverPath();
/* An App shortcut pressed while a manager session holds the manager
 * operation lock: its number, for that session's worker (shortcut_dispatch). */
static const char kShortcutHandoverPath[] = "/dev/shmem/nbt-manager.shortcut-pending";
/* kShortcutHandoverPath (tests: NBT_TEST_SHORTCUT_HANDOVER). */
const char *shortcutHandoverPath();
bool phoneWakeParse(const char *text, size_t size, PhoneWake &wake);
bool phoneWakeRead(const char *path, PhoneWake &wake);
bool phoneWakeWrite(const char *path, const PhoneWake &wake);
const char *phoneWakeName(PhoneWakeState state);
PhoneWakeState phoneWakeRule(bool enabled, bool speedKnown, unsigned speed, uint64_t speedMs,
                             bool idriveAlone, bool contextSafe, uint64_t contextMs,
                             bool alreadyOpen, uint64_t now);
bool phoneSpeed(const char *json, unsigned &speed);
/* `{"<key>":<0 to 65535>}`, a car data value such as driving.gear. */
bool phoneCarValue(const char *json, const char *key, unsigned &value);
/* iDrive's reverse or parking view: driving.gear 2 (reverse) or
 * sensors.PDCStatus 1 (park assist on), NBT-AAD's car-verified values; -1 is
 * unknown. */
/* LayerManagerControl `get layer 0x80000000`: the surfaces of its render order
 * other than iDrive's 256, at most `max`; -2 when 256 is not in it, -1 when the
 * order is missing or there are more than `max` (the panel then counts as busy). */
int phoneRenderOthers(const char *output, int *others, int max);
/* Reads all a non-blocking pipe holds into out[used..], NUL-terminated: 1 once
 * its writer has closed it, 0 while more may come, -1 on an error or when
 * `size` bytes do not hold it. */
int phoneDrain(int fd, char *out, size_t size, size_t &used);
/* `get surface <id>`: true only for "visibility: 0". */
bool phoneSurfaceHidden(const char *output);
/* The original NBT's launcher `--screen-check` (nbt/display/screen_check.hpp): 1 "SCREEN free",
 * 0 "SCREEN busy 0x<id>" (`window`: the visible camera's or video's WAL id, 0 when no z is
 * free in front of iDrive), -1 anything else. */
int phoneScreenCheck(const char *output, unsigned *window);
bool phoneParking(int gear, int pdc);
/* A car data value (UTF-16) as text for these parsers: what is not printable
 * ASCII becomes '?' (menu titles in the car's language: French "M?dia/Radio");
 * false without a value or when it does not fit in `size`. */
bool phoneCarText(const unsigned short *value, char *out, size_t size);
/* The visible context number of an `hmi.graphicalContext` value. */
bool phoneContextRead(const char *json, int &context);
/* A screen the phone may open the manager over: any but a camera view or a
 * Bluetooth pairing's phone-name screen (the list in phone_wake.cpp). */
bool phoneContextSafe(const char *json);
} // namespace gui
} // namespace nbt
#endif
