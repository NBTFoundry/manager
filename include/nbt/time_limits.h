// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TIME_LIMITS_H
#define NBT_TIME_LIMITS_H

/* The time limits that depend on one another, in ms. Whoever
 * waits for another gives it longer than that one's own limit: a process that
 * ends itself and says why is never ended first by the one that watches it.
 * A limit that hangs on one of these belongs here, with its line below. */

/* Signs of life: 'R' to whoever supervises, the menu's liveness line, its order to keep the keys.
 * Whatever beats waits for no disk, tool or display without a shorter limit of its own. */
#define NBT_BEAT_MS 500u
/* NBT: the menu silent this long and a camera or video coming: the launcher uncovers it. */
#define NBT_CAMERA_SILENCE_MS 1500u
/* One call of a running menu to the display, its window opened again included. */
#define NBT_DISPLAY_CALL_MS 2000u
/* No heartbeat for this long: the process is ended. */
#define NBT_SILENCE_MS 3000u
/* The plugin keeps iDrive held for a menu last heard of this long ago: the launcher, which then
 * puts iDrive back, has ended it by then. One that is gone counts at once. */
#define NBT_HOLD_LIVENESS_MS 3500u
/* A process that let go of its supervisor is ending (QNX frees its screen and GL then). */
#define NBT_PROCESS_EXIT_GRACE_MS 3000u

/* The menu asks an idle worker this often whether it answers, takes one for late, then for silent
 * (its own beats stop). A request has NBT_REPLY_MS: a worker that waits for a slow disk does not
 * hang. */
#define NBT_PING_MS 1000u
#define NBT_WORKER_OVERDUE_MS 1500u
#define NBT_WORKER_ALIVE_MS 3000u
#define NBT_REPLY_MS 15000u
/* The launcher, for the menu of a worker that is gone: it sees it and closes by itself. */
#define NBT_WORKER_GONE_MS 3000u

/* An application update's check, and a manager update's: the version before
 * stays until it has passed. */
#define NBT_UPDATE_CHECK_MS 3500u
#define NBT_MANAGER_CHECK_MS 5000u
/* The menu's first window. */
#define NBT_WINDOW_OPEN_MS 4000u
/* SIGTERM to SIGKILL, for a process and its host. */
#define NBT_PROCESS_STOP_GRACE_MS 5000u
/* Everything the manager runs, before a restart: a menu and its worker one after the other. */
#define NBT_STOP_ALL_MS 12000u
/* The launcher, for a worker whose GUI is gone: it stops its own child first. */
#define NBT_WORKER_STOP_MS 6000u
/* The worker, for an application's host: SIGKILL, then given up. */
#define NBT_HOST_KILL_MS 8000u
#define NBT_HOST_GIVE_UP_MS 15000u
/* The worker's first answer to the GUI, and a process's ready byte. A start
 * reads its program, settings and files first, on a disk that may stand still. */
#define NBT_FIRST_ANSWER_MS 10000u
#define NBT_PROCESS_READY_MS 15000u
#define NBT_PROCESS_READY_TEXT "15 s"
/* A start waits this long for the host to take its lock. */
#define NBT_HOST_START_MS 3000u

/* An opening: another job of the launcher's ends, the menu runs, and the phone hears "busy". */
#define NBT_OPEN_LOCK_MS 5000u
#define NBT_HOLD_START_MS 10000u
#define NBT_PHONE_OPEN_MS 20000u
/* iDrive does not answer the hold: the plugin's popup, closed before the next try. */
#define NBT_POPUP_WAIT_MS 900u
#define NBT_HOLD_RETRY_MS 1000u
/* The door for phones says that it lives, and is started again when it has not. */
#define NBT_DOOR_BEAT_MS 1000u
#define NBT_DOOR_LIVE_MS 4000u

#if defined(__cplusplus) && __cplusplus >= 201103L /* iDrive's plugin has an older compiler */
#define NBT_LONGER(longer, shorter)                                                                \
    static_assert((longer) >= (shorter) + 500u, #longer " must outlast " #shorter)
NBT_LONGER(NBT_CAMERA_SILENCE_MS, 2 * NBT_BEAT_MS);
NBT_LONGER(NBT_SILENCE_MS, NBT_CAMERA_SILENCE_MS);
NBT_LONGER(NBT_SILENCE_MS, NBT_DISPLAY_CALL_MS);
NBT_LONGER(NBT_HOLD_LIVENESS_MS, NBT_SILENCE_MS);
NBT_LONGER(NBT_WORKER_OVERDUE_MS, NBT_PING_MS);
NBT_LONGER(NBT_WORKER_ALIVE_MS, NBT_WORKER_OVERDUE_MS);
NBT_LONGER(NBT_WORKER_GONE_MS, NBT_PING_MS);
NBT_LONGER(NBT_REPLY_MS, NBT_HOST_START_MS);
NBT_LONGER(NBT_UPDATE_CHECK_MS, NBT_SILENCE_MS);
/* A worker that hangs as the check starts is known to be late before it ends. */
NBT_LONGER(NBT_MANAGER_CHECK_MS, NBT_PING_MS + NBT_WORKER_OVERDUE_MS);
NBT_LONGER(NBT_MANAGER_CHECK_MS, NBT_SILENCE_MS);
NBT_LONGER(NBT_PROCESS_READY_MS, NBT_WINDOW_OPEN_MS);
NBT_LONGER(NBT_PROCESS_READY_MS, NBT_FIRST_ANSWER_MS);
NBT_LONGER(NBT_WORKER_STOP_MS, NBT_PROCESS_STOP_GRACE_MS);
NBT_LONGER(NBT_HOST_KILL_MS, NBT_PROCESS_STOP_GRACE_MS);
NBT_LONGER(NBT_HOST_GIVE_UP_MS, NBT_HOST_KILL_MS);
NBT_LONGER(NBT_STOP_ALL_MS, NBT_PROCESS_STOP_GRACE_MS + NBT_WORKER_STOP_MS);
NBT_LONGER(NBT_STOP_ALL_MS, NBT_HOST_KILL_MS);
NBT_LONGER(NBT_HOLD_START_MS, NBT_OPEN_LOCK_MS);
NBT_LONGER(NBT_PHONE_OPEN_MS, NBT_HOLD_START_MS);
NBT_LONGER(NBT_DOOR_LIVE_MS, 2 * NBT_DOOR_BEAT_MS);
static_assert(NBT_HOLD_RETRY_MS > NBT_POPUP_WAIT_MS, "the popup is closed before the next try");
#undef NBT_LONGER
#endif

#endif
