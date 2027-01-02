// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_WORKER_HPP
#define NBT_WORKER_WORKER_HPP

#include "nbt/core/secure.hpp"
#include "nbt/core/span.hpp"
#include "nbt/core/status.hpp"
#include "nbt/core/unique_fd.hpp"
#include "nbt/package.h"
#include "nbt/process/child_process.hpp"
#include "nbt/process/host_control.hpp"
#include "nbt/storage/managed_root.hpp"
#include "nbt/time_limits.h"
#include "nbt/worker/install_check_log.hpp"
#include "nbt/worker/session.hpp"
#include "nbt/worker/update_batch.hpp"
#include "nbt/worker/update_run.hpp"
#include "nbt/worker/worker_job.hpp"
#include "nbt/worker/worker_tasks.hpp"

namespace nbt {
namespace worker {

static const uint64_t kHostKillMs = NBT_HOST_KILL_MS;
static const uint64_t kHostGiveUpMs = NBT_HOST_GIVE_UP_MS;
static const uint64_t kWatchMs = UINT64_C(5) * 60 * 1000;

enum class State { Idle, Session, Verified, Installing, Installed, Failed };
enum class Operation { None, Stop, Install, Restore, Confirmed, Fault, HostStop, HostInstall };
enum class Ended { None, Cancelled, Expired };
/* Screen: started or shown, and its host has the application surface, so the
 * GUI hands it the panel. ScreenTaken: another application's host has it.
 * Incompatible: this manager does not run it until it is updated (app_compat.h). */
enum class StartResult {
    Started,
    AlreadyRunning,
    Screen,
    ScreenTaken,
    Quarantined,
    Incompatible,
    UsbBusy
};

struct WorkerState {
    WorkerState();

    process::ChildProcess child;
    Session session;
    Ended ended;
    bool generic;
    bool newApp;                // the session's package installs an application not installed here
    bool managerUpdate = false; // the session's upload is a manager release (manager_upload.cpp)
    bool patch = false;         // the upload is a patch, not yet checked (worker_patch.cpp)
    bool patchRefused = false;  // the last one was: the phone sends the full package
    char managerInstalled[49] = {}; // the running manager's version, for STATUS
    // The pending package's signer (nbt/signers.h) and, for a developer key,
    // its name, which the car's review shows.
    char signer[65] = {};
    char developer[33] = {};
    // The pending package's permissions, and those an update adds (nbt/permissions.h).
    unsigned permissions = 0, newPermissions = 0;
    UpdateRun run;     // "Update all" from a phone (update_run.hpp)
    UpdateBatch batch; // "Update all" as one batch (update_batch.hpp)
    nbt_package pending;
    char app[NBT_ID_MAX + 1];
    char hostApp[NBT_ID_MAX + 1];
    uint64_t hostStopMs;
    bool hostKilled;
    char message[128];
    uint64_t installStartedMs;
    core::UniqueFd updateLock;
    bool previouslyRunning;
    bool serviceWasRunning = false; // its service ran alone: started again after an update
    bool settingsFailed;
    // The self test as a paired phone sees it (its phone page, self_test.hpp): its
    // runs counted since this worker started, and one under way since
    // SELFTEST PREPARE (ended by REPORT or LAST, or given up after ten minutes).
    unsigned selfTestRun = 0;
    uint64_t selfTestSinceMs = 0; // 0: none under way
    core::SecureBytes<32> approved;
    Operation op;
    State state;
};

class Worker {
public:
    Worker(storage::ManagedRoot &root, process::ChildRunner &children, process::HostControl &hosts);
    ~Worker();
    Worker(const Worker &) = delete;
    Worker &operator=(const Worker &) = delete;

    storage::ManagedRoot &root() {
        return root_;
    }
    /* Called before an application's host starts, whatever asked for it (the
     * menu, the restart after an update): what the host needs is freed there. */
    typedef void (*HostStartHook)(void *context, const char *app);
    void setHostStartHook(HostStartHook hook, void *context) {
        hostStartHook_ = hook;
        hostStartContext_ = context;
    }
    WorkerState &state() {
        return state_;
    }
    const WorkerState &state() const {
        return state_;
    }

    core::Status openSession(const char *app, uint64_t nowMs);
    void pageOpened();
    core::Result<core::UniqueFd> uploadBegin(uint64_t nowMs);
    core::Status uploadEnd(uint64_t nowMs);
    void uploadAbort();
    core::Result<StartResult> start(const char *app, uint64_t nowMs);
    core::Status stop(const char *app, uint64_t nowMs);
    /* Uninstalls a stopped application: an NBT_APP_REMOVE* result
     * (nbt/app_remove.h), BUSY while a session, install or stop is under way. */
    core::Result<int> remove(const char *app, uint64_t nowMs);
    core::Result<bool> running(const char *app);
    // Whether the application's service runs (docs/service-bridge.md).
    core::Result<bool> serviceRunning(const char *app);
    core::Status approve(const unsigned char digest[32], uint64_t nowMs);
    void cancel(uint64_t nowMs);
    void poll(uint64_t nowMs);
    void shutdown();

    /* The slow steps on their own thread (worker_jobs.cpp). */
    bool initializeJobs();
    /* Installing, or a verification, copy or SETUP on the job's thread. */
    bool busy() const;
    void sets(fd_set *readers, int *highest) const;
    /* SETUP on the job's thread; false when busy. Its outcome once, from
     * takeSetup: nbt_manager_refresh_installed's result and changes. */
    bool startSetup(const char *hmiRoot);
    bool takeSetup(int *result, unsigned *changed, char *error, size_t size);
    /* The self test's preparation on the job's thread (self_test.hpp); false
     * when busy. Its outcome once, from takeSelfTest. */
    bool startSelfTest();
    bool takeSelfTest(int *result, SelfTestPrepared *prepared);
    /* A USB scan or import on the job's thread (usb_files.hpp); false when
     * busy. Its end sets `usb`'s phase. */
    bool startFiles(UsbFiles &usb, bool importing, uint64_t nowMs);
    /* A step handed to the job and not yet collected; collectTask() collects
     * an ended one (poll() does too, with the rest of the worker's work). */
    bool taskPending() const {
        return task_.task != Task::None;
    }
    bool collectTask(uint64_t nowMs) {
        return finishTask(nowMs);
    }
    /* "Update all" as one batch (update_batch.cpp): its review's digest, its end. */
    bool batchDigest(unsigned char digest[32]) const;
    void batchEnd();

private:
    core::Status fail(const char *message);
    core::Status selectApp(const char *app);
    core::Status removeSessionUpload();
    core::Status removeUpload();
    void watchEnd();
    void sessionEnd(uint64_t nowMs, Ended ended);
    core::Status reject(const char *reason);
    core::Status bindUpload();
    core::Status bindNewApp(const char *app);
    core::Status installNew(const unsigned char digest[32], uint64_t nowMs);
    bool uploadIsManagerRelease();
    core::Status bindManager();
    core::Status checkUpload(uint64_t nowMs);
    bool uploadIsPatch(bool &manager);
    void clearPackage(const char *message);
    void refusePatch(const char *reason);
    void managerRebuilt(uint64_t nowMs);
    core::Status approveManager(const unsigned char digest[32], uint64_t nowMs);
    core::Status approveUpdate(const unsigned char digest[32], uint64_t nowMs);
    core::Status beginStop(Operation op, uint64_t nowMs);
    void releaseUpdateLock();
    core::Status beginHostStop(const char *app, Operation op, uint64_t nowMs);
    // After an update: the application again when it ran, else its service when that ran.
    core::Status restartAfterUpdate();
    core::Status hostStart();
    void restoreFinish(uint64_t nowMs);
    void restoreBegin(uint64_t nowMs);
    void install(uint64_t nowMs);
    void cancel(uint64_t nowMs, Ended ended);
    void expire(uint64_t nowMs);
    void installed();
    core::Result<bool> hostGone(uint64_t nowMs);
    void continueOperation(uint64_t nowMs);
    void startTask(uint64_t nowMs);
    bool finishTask(uint64_t nowMs);
    void verified();
    void installNewDone();
    void batchKeep(uint64_t nowMs);
    core::Status batchAdmits(const char *app, int installed);
    void batchClose(BatchPhase upTo);
    void batchLeaveOut(uint64_t nowMs);
    void batchReceived(uint64_t nowMs);
    core::Status batchApprove(const unsigned char digest[32], uint64_t nowMs);
    void batchStart(uint64_t nowMs);
    void batchChecked(uint64_t nowMs);
    void batchAdvance(uint64_t nowMs);
    void installCopied(uint64_t nowMs);

    storage::ManagedRoot &root_;
    process::ChildRunner &children_;
    process::HostControl &hosts_;
    WorkerState state_;
    InstallCheckLog checkLog_;
    bool shutdown_;
    WorkerJob job_;
    TaskContext task_;
    core::UniqueFd taskLease_; // the application's lease while its update copies
    bool setupReady_ = false;
    bool selfTestReady_ = false;
    Ended cancelAfterTask_ = Ended::None; // a CANCEL during a verification
    HostStartHook hostStartHook_ = nullptr;
    void *hostStartContext_ = nullptr;
};

} // namespace worker
} // namespace nbt

#endif
