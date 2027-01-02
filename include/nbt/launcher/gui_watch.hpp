// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LAUNCHER_GUI_WATCH_HPP
#define NBT_LAUNCHER_GUI_WATCH_HPP

#include "nbt/core/status.hpp"
#include "nbt/launcher/manager_worker.hpp"
#include "nbt/launcher/slot_store.hpp"
#include "nbt/launcher/update_handover.hpp"
#include "nbt/manager_state.h"
#include "nbt/process/child_process.hpp"

#include <stddef.h>

namespace nbt {
namespace launcher {

enum class Ended { Failed, Held, Closed, Update };

/* Watches the GUI and the worker until either ends. Closed: the user closed
 * the GUI; Update: it ended for an approved manager update; Failed: `reason`
 * says what failed and the GUI is stopped. Held: failed too, but the shown GUI left iDrive held
 * for the next one (it lost its worker), and the launcher beats for it.
 *
 * The worker ends when the GUI closes its channel, so at a normal close it is
 * often gone first: the GUI then has NBT_WORKER_GONE_MS to end by itself, and how it
 * ended is what is reported. The worker is named only when the GUI ran on
 * without it, or stopped its heartbeat for it. */
core::Status watchGui(process::ChildProcess &gui, ManagerWorker &worker, SlotStore &store,
                      nbt_manager_state &state, bool &trial, UpdateHandover &handover, Ended &ended,
                      char *reason, size_t size, int &fault);

} // namespace launcher
} // namespace nbt

#endif
