// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/worker.hpp"

#include "nbt/app_faults.h"
#include "nbt/app_host.h"
#include "nbt/app_provision.h"
#include "nbt/app_remove.h"
#include "nbt/bridge.h"
#include "nbt/core/system.hpp"
#include "nbt/fs.h"
#include "nbt/lifecycle/transactions.hpp"
#include "nbt/log.h"
#include "nbt/transaction.h"
#include "nbt/usb/ownership.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace worker {
core::Result<StartResult> Worker::start(const char *app, uint64_t nowMs) {
    (void)nowMs;
    if (busy() || state_.op != Operation::None || state_.child.running()) {
        return core::Result<StartResult>::failure(
            core::Status::error(EBUSY, "application unavailable"));
    }
    watchEnd();
    core::Result<bool> isRunning = running(app);
    if (!isRunning.get()) {
        nbt_logf("start %s: %s (errno %d)", app, isRunning.status().message(),
                 isRunning.status().code());
        fail("cannot start application");
        return core::Result<StartResult>::failure(
            core::Status::error(EIO, "cannot start application"));
    }
    if (isRunning.value()) {
        core::Result<bool> shown = hosts_.show(root_, app);
        if (!shown.get()) {
            fail("cannot show running application");
            return core::Result<StartResult>::failure(shown.status());
        }
        snprintf(state_.message, sizeof(state_.message), "%s",
                 shown.value() ? "Application already running" : "Application show requested");
        if (shown.value()) {
            return core::Result<StartResult>::success(StartResult::AlreadyRunning);
        }
        const core::Result<pid_t> host = hosts_.pid(root_, app);
        const pid_t owner = nbt_app_surface_owner(root_.legacy());
        return core::Result<StartResult>::success(host.get() && owner > 0 && owner == host.value()
                                                      ? StartResult::Screen
                                                      : StartResult::Started);
    }
    nbt_installed record;
    char data[NBT_PATH_MAX];
    if (nbt_app_fault_quarantined(root_.legacy(), app)) {
        snprintf(state_.message, sizeof(state_.message), "Application blocked after faults");
        return core::Result<StartResult>::success(StartResult::Quarantined);
    }
    errno = 0; // a check that sets none must not show an earlier call's value
    const char *unusable = !selectApp(app).ok()                             ? "unavailable"
                           : nbt_tx_installed(root_.legacy(), app, &record) ? "record unreadable"
                           : nbt_fs_app_data(root_.legacy(), app, data)     ? "data folder unusable"
                                                                            : NULL;
    if (unusable) {
        nbt_logf("start %s: application %s (errno %d)", app, unusable, errno);
        fail("cannot start application");
        return core::Result<StartResult>::failure(
            core::Status::error(EIO, "cannot start application"));
    }
    nbt_bridge_provider provider;
    nbt_bridge_version grant;
    char error[128];
    nbt_bridge_current(&provider);
    if (nbt_bridge_check(&record.bridge, &provider, provider.versions[0].caps, &grant, error,
                         sizeof(error))) {
        // Disabled until an update makes it compatible (app_compat.h): never started.
        nbt_logf("start %s: needs an update: %s", app, error);
        snprintf(state_.message, sizeof(state_.message), "Application needs an update");
        return core::Result<StartResult>::success(StartResult::Incompatible);
    }
    if (nbt_bridge_cap_has(grant.caps, "accessory")) {
        usb::Ownership probe;
        if (!probe.acquire()) {
            return core::Result<StartResult>::success(StartResult::UsbBusy);
        }
    }
    // One application at a time has the surface the GUI can put on the panel.
    const bool screen = nbt_bridge_cap_has(grant.caps, "show");
    if (screen && nbt_app_surface_owner(root_.legacy()) != 0) {
        snprintf(state_.message, sizeof(state_.message), "Another application has the screen");
        return core::Result<StartResult>::success(StartResult::ScreenTaken);
    }
    const core::Status started = hostStart();
    if (!started.ok()) {
        nbt_logf("start %s: %s (errno %d)", app, started.message(), started.code());
        fail("cannot start application");
        return core::Result<StartResult>::failure(
            core::Status::error(EIO, "cannot start application"));
    }
    snprintf(state_.message, sizeof(state_.message), "Application started");
    return core::Result<StartResult>::success(screen ? StartResult::Screen : StartResult::Started);
}

} // namespace worker
} // namespace nbt
