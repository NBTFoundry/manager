// SPDX-License-Identifier: MPL-2.0
/* Wire/shared-memory constants and types for preloaded input capture. */
#ifndef NBT_CAPTURE_PROTOCOL_H
#define NBT_CAPTURE_PROTOCOL_H

#include "nbt/ccs.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NBT_CAPTURE_CONTROL_VERSION 1u
/* Next to iDrive's environment file, so neither can exist without the other
 * after a firmware update of /opt (docs/hmi-restart.md). */
#define NBT_CAPTURE_SHIM_PATH "/var/opt/nbt-manager/state/manager/libnbt-capture.so"
/* Where dev91-dev103 kept it; recognised so it can be moved and removed. */
#define NBT_CAPTURE_LEGACY_SHIM_PATH "/opt/hmi/ID5/data/ro/NbtCapture/libnbt-capture.so"
#define NBT_CAPTURE_CONTROL_PATH "/dev/shmem/nbt-manager-capture"
#define NBT_CAPTURE_LIVENESS_PATH "/dev/shmem/nbt-manager-gui-live"
#define NBT_CAPTURE_DIAG_PATH "/dev/shmem/nbt-manager-capture-diag"
#define NBT_CAPTURE_DSI_BASE_LIB "libsys_dsi_base.gpp.so.4"
/* The audio connection iDrive is not to see while its holder lives
 * (docs/input-capture.md, "The media connection"): "NBTROUTE1 <pid> <connection,
 * hex>\n", written before the connection is built by whoever builds it (the
 * SDK's audio route, told by NBT_AUDIO_ROUTE_NOTE) and removed after. */
#define NBT_CAPTURE_ROUTE_PATH "/dev/shmem/nbt-audio-route"
/* ConnectionMaster's connection table as it is, hidden rows included, written
 * by the shim at each change: "NBTTABLE1[ <connection, hex>]...\n" (the SDK's
 * audio route, told by NBT_AUDIO_TABLE, builds again what its connection took
 * the place of). */
#define NBT_CAPTURE_TABLE_PATH "/dev/shmem/nbt-audio-table"
/* The number keys are iDrive's while its holder lives and the manager captures
 * (nbt/capture/number_keys.h): "NBTKEYS1 <pid>\n", written by the host of an
 * application that declares `number-keys` while it is shown. */
#define NBT_CAPTURE_NUMBER_KEYS_PATH "/dev/shmem/nbt-number-keys"
/* iDrive's environment file (starter.cfg <EnvFile>): while it exists, the
 * process manager starts iDrive with the shim. The shim deletes it as soon as
 * it is loaded into iDrive, so each arming covers one start
 * (docs/hmi-restart.md). */
#define NBT_CAPTURE_HMI_ENV_PATH "/var/opt/nbt-manager/state/manager/hmi.env"

#define NBT_CAPTURE_CACHE_MS 100u
#define NBT_CAPTURE_DEFAULT_WATCHDOG_MS 1500u
#define NBT_CAPTURE_MIN_WATCHDOG_MS 500u
/* A hung or dead GUI gives iDrive its controller back within 1.5 s, always:
 * the shim refuses any record asking for longer (installs included). */
#define NBT_CAPTURE_MAX_WATCHDOG_MS 1500u
#define NBT_CAPTURE_ESCAPE_HOLD_MS 5000u

#define NBT_CAPTURE_CONTROL_MAX 256u
#define NBT_CAPTURE_DIAG_MAGIC 0x4E425444u /* "NBTD" */
#define NBT_CAPTURE_DIAG_VERSION 1u
#define NBT_CAPTURE_DIAG_SLOTS 32u

/* HmiMain3D's CPxyCECenterStack (FBlock 0x15) registers C01 volume button,
 * C02 favourite keys, C03-C07 AM/FM, Audio, Eject, Mode, Skip; only C02 is
 * held back (docs/input-capture.md). */
#define NBT_CAPTURE_FBLOCK_CENTER_STACK 0x15u
#define NBT_CAPTURE_FKT_FAVOURITES 0x0C02u
/* ConnectionMaster's HighSyncConnectionTableExt: the audio connections built,
 * which HmiMain3D's CHmiAudioSink follows (include/nbt/capture/route.h). */
#define NBT_CAPTURE_FBLOCK_CONNECTION_MASTER 0x03u
#define NBT_CAPTURE_FKT_CONNECTION_TABLE 0x0C03u
#define NBT_CAPTURE_TABLE_ROWS_MAX 20u
/* "NBTTABLE1" and 20 rows of " ffff", the line's end and a NUL. */
#define NBT_CAPTURE_TABLE_TEXT_MAX 111u

#define NBT_CAPTURE_OFF 0u
#define NBT_CAPTURE_ON 1u

typedef enum {
    NBT_CAP_DECISION_FORWARD = 0,
    NBT_CAP_DECISION_SUPPRESS = 1,
    NBT_CAP_DECISION_ESCAPE = 2
} nbt_capture_decision;

typedef enum {
    NBT_CAPTURE_DIAG_INIT = 1,
    NBT_CAPTURE_DIAG_OBSERVE = 2,
    NBT_CAPTURE_DIAG_SUPPRESS = 3,
    NBT_CAPTURE_DIAG_ESCAPE = 4,
    NBT_CAPTURE_DIAG_EXPIRED = 5,
    /* The real DSIClientDataResponse was not found: nothing can be forwarded. */
    NBT_CAPTURE_DIAG_UNRESOLVED = 6,
    /* A BACK hold stopped counting toward the escape: capture went off or a
     * new capture generation began before its release was seen. */
    NBT_CAPTURE_DIAG_HOLD_DROPPED = 7,
    /* The hidden audio connection was taken out of the connection table sent
     * to iDrive (detail 1), or its row alone was held (detail 2); the observer
     * build only records it. */
    NBT_CAPTURE_DIAG_ROUTE_HIDDEN = 8,
    /* A key handed to iDrive (nbt/capture/key.h): detail 1 or 2 the press (in
     * another FBlock's envelope or the controller's), 3 the release, 4 none
     * sent (no envelope in time); inst the knob's instance, flags the slot. */
    NBT_CAPTURE_DIAG_KEY = 9,
    /* BACK kept from iDrive while an application holds its screen
     * (nbt/capture/back.h): detail 1 a press held, 3 its release (flags 1
     * held too, the older controller's event; 0 let through, the knob's). */
    NBT_CAPTURE_DIAG_BACK = 10,
    NBT_CAPTURE_DIAG_BLUETOOTH_MEDIA = 11,
    /* A controller or centre-stack key that reached iDrive: detail one of
     * NBT_CAPTURE_NATIVE_* below (0 from an older shim). */
    NBT_CAPTURE_DIAG_NATIVE_KEY = 12,
    /* OPTION kept from iDrive while an application holds its screen, as
     * NBT_CAPTURE_DIAG_BACK. */
    NBT_CAPTURE_DIAG_OPTION = 13
} nbt_capture_diag_kind;

/* What a key that reached iDrive says of the driver's intent
 * (nbt_capture_native_key, nbt/capture/classifier.h): the detail of an
 * NBT_CAPTURE_DIAG_NATIVE_KEY record. Only MODE says "the driver chose another
 * function of iDrive's"; FAVOURITE and SOURCE may have (nbt/gui/app_return.hpp). */
#define NBT_CAPTURE_NATIVE_UNKNOWN 0u /* an older shim: any of the below */
/* The knob's push or tilt, BACK, OPTION, any key's release, a finger resting on
 * a number key, eject, skip: iDrive's own screen takes it. */
#define NBT_CAPTURE_NATIVE_PLAIN 1u
#define NBT_CAPTURE_NATIVE_MODE 2u      /* MENU or a mode key (COM, MEDIA, NAV, MAP) pressed */
#define NBT_CAPTURE_NATIVE_FAVOURITE 3u /* a number key pressed: its favourite runs */
#define NBT_CAPTURE_NATIVE_SOURCE 4u    /* the centre stack's AM/FM or MODE key, press or release */

/* Versioned bounded control record written by GUI and read by shim. */
typedef struct {
    uint32_t version;
    int32_t gui_pid;
    uint64_t session_id;
    uint64_t generation;
    uint8_t state; /* NBT_CAPTURE_OFF or NBT_CAPTURE_ON */
    uint8_t knob_instance;
    uint8_t ccs_instance;
    uint8_t instances[NBT_CCS_INSTANCES_MAX];
    size_t instance_count;
    uint8_t knob_back_slot;
    uint8_t ccs_back_slot;
    uint32_t watchdog_ms;
    uint8_t escape_enabled;
} nbt_capture_control;

/* Non-destructive view of libsys_dsi_base's 64-byte C stream struct. */
typedef struct {
    uint32_t capacity;
    uint32_t populated;
    uint32_t channel;
    uint32_t read_pos;
    const unsigned char *buffer;
    uint32_t error_flag;
    uint32_t reserved[7];
    uint32_t flags;
} nbt_dsi_c_stream;

typedef struct {
    uint8_t is_candidate;
    uint8_t has_most;
    uint8_t fblock;
    uint8_t inst;
    uint16_t fkt;
    uint8_t op;
    uint8_t has_hard_back;
    uint8_t hard_back_held;
    uint8_t favourites_down; /* any favourite key touched or pressed */
    /* The favourite key furthest down, (key 1 to 8) << 4 | its state (1 touched,
     * 2 pressed), 0 with every key up: the detail of the message's forwarded
     * or held record (0 from an older shim). */
    uint8_t favourite;
    uint8_t hard_keys; /* the controller's hard key slots down, a bit per slot */
    uint8_t knob;      /* the controller's turn, push or tilt, not a hard key */
} nbt_capture_packet;

/* Lock-free shared-memory diagnostic ring slot (32 bytes). */
typedef struct {
    volatile uint32_t seq;
    uint8_t kind;
    uint8_t inst;
    uint8_t op;
    uint8_t flags;
    uint64_t timestamp_ms;
    uint64_t generation;
    uint16_t fkt;
    uint8_t fblock; /* 0 from shims before dev115 (then "reserved") */
    /* Escape, dropped hold: BACK held, 100 ms units, 255 = 25.5 s or more. The
     * favourite keys (0x15, 0xC02) forwarded or held: nbt_capture_packet's
     * `favourite`. A native key: NBT_CAPTURE_NATIVE_*. */
    uint8_t detail;
    uint32_t seq_end;
} nbt_capture_diag_slot;

typedef struct {
    volatile uint32_t magic;
    volatile uint32_t version;
    volatile uint8_t observer_mode;
    uint8_t reserved[3];
    volatile int32_t pid;
    volatile uint32_t write_seq;
    volatile uint32_t dropped;
    nbt_capture_diag_slot slots[NBT_CAPTURE_DIAG_SLOTS];
} nbt_capture_diag_shm;

#ifdef __cplusplus
}
#endif
#endif
