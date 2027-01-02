// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TIME_LIMITS_H
#define NBT_TIME_LIMITS_H

/* The time limits that depend on one another, in ms. Whoever
 * waits for another gives it longer than that one's own limit: a process that
 * ends itself and says why is never ended first by the one that watches it.
 * A limit that hangs on one of these belongs here, with its line below. */

/* One call of a running menu to the display, its window opened again included. */
#define NBT_DISPLAY_CALL_MS 2000u
/* No heartbeat for this long: the process is ended. What beats (each 500 ms)
 * waits for no disk, tool or display without a shorter limit of its own. */
#define NBT_SILENCE_MS 3000u
/* An application update's check, and a manager update's: the version before
 * stays until it has passed. */
#define NBT_UPDATE_CHECK_MS 3500u
#define NBT_MANAGER_CHECK_MS 5000u
/* The menu's first window. */
#define NBT_WINDOW_OPEN_MS 4000u
/* SIGTERM to SIGKILL, for a process and its host. */
#define NBT_PROCESS_STOP_GRACE_MS 5000u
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

#ifdef __cplusplus
#define NBT_LONGER(longer, shorter)                                                                \
    static_assert((longer) >= (shorter) + 500u, #longer " must outlast " #shorter)
NBT_LONGER(NBT_SILENCE_MS, NBT_DISPLAY_CALL_MS);
NBT_LONGER(NBT_UPDATE_CHECK_MS, NBT_SILENCE_MS);
NBT_LONGER(NBT_MANAGER_CHECK_MS, NBT_SILENCE_MS);
NBT_LONGER(NBT_PROCESS_READY_MS, NBT_WINDOW_OPEN_MS);
NBT_LONGER(NBT_PROCESS_READY_MS, NBT_FIRST_ANSWER_MS);
NBT_LONGER(NBT_WORKER_STOP_MS, NBT_PROCESS_STOP_GRACE_MS);
NBT_LONGER(NBT_HOST_KILL_MS, NBT_PROCESS_STOP_GRACE_MS);
NBT_LONGER(NBT_HOST_GIVE_UP_MS, NBT_HOST_KILL_MS);
#undef NBT_LONGER
#endif

#endif
