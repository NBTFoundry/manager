// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_H
#define NBT_PROCESS_H

#include "nbt/fs.h"
#include <stdint.h>
#include <sys/types.h>

typedef struct {
    pid_t pid;
    int ready_fd;
    int lease_fd;
    uint64_t started_ms;
    uint64_t ready_ms;
    uint64_t last_heartbeat_ms;
    uint64_t stop_ms;
    int ready;
    int stopping;
    int killed;
    int exit_status;
    int exit_signal;
    /* Why nbt_process_poll returned -1 (NBT_PROCESS_FAULT_*), else 0. */
    int fault;
    /* 1 once the ready pipe closed or the lease dropped while still running:
     * the exit gets NBT_PROCESS_EXIT_GRACE_MS from closed_ms. */
    int closed;
    uint64_t closed_ms;
    /* The last nbt_process_poll, and how long before it nobody had looked, when
     * that was more than NBT_PROCESS_AWAY_MS (else 0). */
    uint64_t looked_ms;
    uint64_t away_ms;
} nbt_process;

#define NBT_PROCESS_FAULT_NOT_READY 1 /* no ready byte within NBT_PROCESS_READY_MS */
/* A start reads its program, settings and files first: on a disk that stands still for some
 * seconds 5 s ended healthy ones, and three of them blocked the application. */
#define NBT_PROCESS_READY_MS 15000u
#define NBT_PROCESS_READY_TEXT "15 s"
#define NBT_PROCESS_FAULT_HEARTBEAT 2 /* no heartbeat for 3 s */
#define NBT_PROCESS_FAULT_PROTOCOL 3  /* a byte other than 'R' on the ready pipe */
#define NBT_PROCESS_FAULT_RELEASED 4  /* ready pipe closed or lease dropped, still running */

/* A process that closed its ready pipe or dropped its lease is ending: its
 * exit may take this long (QNX frees its screen and GL resources at exit). */
#define NBT_PROCESS_EXIT_GRACE_MS 3000u

#define NBT_PROCESS_STOP_GRACE_MS 5000u

/* Only applications implementing the readiness and lease contract are eligible. */
int nbt_process_start(nbt_fs *fs, const char *app, nbt_process *child, uint64_t now_ms);
/* As nbt_process_start, with this environment (NULL-terminated; the default
 * is empty). */
int nbt_process_start_env(nbt_fs *fs, const char *app, char *const *environment, nbt_process *child,
                          uint64_t now_ms);
/* Host-only user launch: pass the fresh status descriptor as child fd 5 and
 * the application's end of the MOST socket as fd 6. Both remain owned by the
 * caller; -1 grants no descriptor. */
int nbt_process_start_host(nbt_fs *fs, const char *app, char *const *environment, int status_fd,
                           int most_fd, nbt_process *child, uint64_t now_ms);
/* The bridge descriptors a host passes to its application, each -1 for none
 * and kept by the caller: status fd 5, most fd 6, gamepad fd 7, controller
 * fd 8, hold fd 9, diag fd 10 companion fd 11, touch fd 12, mic fd 13,
 * someip fd 14, dsi fd 15, accessory fd 16, wifi fd 17, spp fd 18, tap
 * fd 19, capture fd 20 and HUD fd 21 (docs/app-bridge.md). */
typedef struct {
    int status, most, gamepad, controller, hold, diag, companion, touch, mic, someip, dsi,
        accessory, wifi, spp, tap, capture, hud;
    int service; /* 1: the application's service, holding service.lease instead of lease */
} nbt_app_channels;
int nbt_process_start_host_channels(nbt_fs *fs, const char *app, char *const *environment,
                                    const nbt_app_channels *channels, nbt_process *child,
                                    uint64_t now_ms);
/* The manager GUI of `slot`, given the launcher's environment and its end of
 * the worker channel as fd 5 (`--worker-fd 5`); the caller keeps worker_fd. */
int nbt_process_start_manager(nbt_fs *fs, unsigned slot, int worker_fd, nbt_process *child,
                              uint64_t now_ms);
/* A caller that was itself held up (the whole unit stood still, a slow disk, a
 * call to iDrive) may look again before the child ran: more than this after its
 * last look, the child's time limits start again. */
#define NBT_PROCESS_AWAY_MS 1000u
/* Returns 1 while running, 0 when exited, -1 on a contract or I/O failure. Call
 * it several times a second, with the clock read just before. */
int nbt_process_poll(nbt_process *child, uint64_t now_ms);
/* Healthy: ready, heartbeating and holding its lease for NBT_HEALTHY_MS (an
 * application started with the car). An update is confirmed sooner, below. */
#define NBT_HEALTHY_MS 10000u
int nbt_process_healthy(const nbt_process *child, uint64_t now_ms);
/* An application update's check is shorter: the previous version is kept
 * until it passes, and a start that fails does so in its first seconds. */
#define NBT_UPDATE_CHECK_MS 3000u
/* A manager update's check, ten seconds before 0.59.2: a release that cannot
 * start or freezes shows it in the first seconds, a silent GUI after three. */
#define NBT_MANAGER_CHECK_MS 5000u
/* The byte of gui.lock the manager GUI holds while its worker is overdue with an
 * answer: the launcher does not confirm the update meanwhile. */
#define NBT_GUI_LOCK_OVERDUE 2
int nbt_process_healthy_for(const nbt_process *child, uint64_t now_ms, uint64_t for_ms);
/* Sends `signal_number` to the child's process group when it leads one, else
 * to the child (as stop does); 0 or -1 with errno. */
int nbt_process_signal(const nbt_process *child, int signal_number);
/* Blocking stop: SIGTERM, then SIGKILL after the grace period. */
int nbt_process_stop(nbt_process *child);
/* Non-blocking stop for event loops. terminate sends SIGTERM once and records
 * the time; reap returns 1 while the child is still exiting, 0 once it has been
 * reaped and its descriptors closed, -1 on failure. reap sends SIGKILL once the
 * grace period has elapsed. */
int nbt_process_terminate(nbt_process *child, uint64_t now_ms);
int nbt_process_reap(nbt_process *child, uint64_t now_ms);

#endif
