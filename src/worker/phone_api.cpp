// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/phone_api.hpp"
#include "nbt/core/system.hpp"
#include "nbt/crypto/ec_public_key.hpp"
#include "nbt/install_progress.h"
#include "nbt/util.h"
#include "nbt/worker/phone_companion.hpp"
#include "nbt/worker/phone_crashes.hpp"
#include "nbt/worker/phone_icon.hpp"
#include "nbt/worker/phone_link.hpp"
#include "nbt/worker/phone_network.hpp"
#include "nbt/worker/phone_routes.hpp"
#include "nbt/worker/worker.hpp"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
namespace nbt {
namespace worker {
PhoneApi::PhoneApi(Worker &worker)
    : worker_(worker), root_(worker.root()), phones_(root_), developers_(root_),
      actions_(worker, phones_, developers_), files_(worker), door_(false), usb_(false),
      receiving_(false), systemLog_(false), wakeMs_(0), wakeToldMs_(0), heardMs_(0),
      heardKeptMs_(0), bssid_(), host_(), wakePath_(), heardPath_() {
}
void PhoneApi::address(const char *host, const char *bssid, bool usb) {
    usb_ = usb;
    snprintf(host_, sizeof(host_), "%s", host);
    snprintf(bssid_, sizeof(bssid_), "%s", bssid);
}
bool PhoneApi::initialize(bool door) {
    door_ = door;
    if (!phones_.initialize() || !developers_.initialize()) {
        return false;
    }
    if (!door && nbt_fs_unlink(root_.legacy(), NBT_FS_PHONE_UPLOAD, "manager", NULL) &&
        errno != ENOENT) {
        return false;
    }
    snprintf(wakePath_, sizeof(wakePath_), "/dev/shmem/nbt-manager.wake");
    snprintf(heardPath_, sizeof(heardPath_), "/dev/shmem/nbt-manager.phone-heard");
#ifdef NBT_TESTING
    if (!root_
             .path(NBT_FS_PHONE_WAKE, "manager", NULL,
                   core::Span<char>(wakePath_, sizeof(wakePath_)))
             .ok() ||
        !root_
             .path(NBT_FS_PHONE_HEARD, "manager", NULL,
                   core::Span<char>(heardPath_, sizeof(heardPath_)))
             .ok()) {
        return false;
    }
#endif
    core::Result<uint64_t> now = core::monotonicMs();
    heardMs_ = heardKeptMs_ = now.ok() ? phoneHeardRead(heardPath_, now.value()) : 0;
    return true;
}
void PhoneApi::heard(uint64_t now) {
    if (usb_) {
        return;
    }
    heardMs_ = now;
    // Kept for the next worker every 10 s at most: the link lasts minutes.
    if (!heardKeptMs_ || now < heardKeptMs_ || now - heardKeptMs_ >= 10000) {
        heardKeptMs_ = now;
        (void)phoneHeardWrite(heardPath_, now);
    }
}
bool PhoneApi::begin(const http::Request &request, uint64_t now) {
    actions_.expire(now);
    if (request.route == http::Nonce) {
        return true;
    }
    const bool files = request.route == http::FilesList || request.route == http::FilesPut ||
                       request.route == http::FilesData || request.route == http::FilesRemove;
    const bool keyChange = request.route == http::KeysAdd || request.route == http::KeysRemove;
    if (door_ &&
        (request.route == http::Pair || request.route == http::Upload ||
         request.route == http::Remove || request.route == http::Status || files || keyChange)) {
        return false;
    }
    if (!nonces_.take(request.nonce, now, usb_) || !nonces_.signatureAllowed(now)) {
        return false;
    }
    if (request.route == http::Pair) {
        return actions_.canPair(now, usb_) && !receiving_ &&
               worker_.state().state != State::Verified &&
               worker_.state().state != State::Installing;
    }
    storage::Phone phone;
    if (request.route == http::Status && actions_.candidate(request.keyId, phone, usb_)) {
        return true;
    }
    if (!phones_.find(request.keyId, phone)) {
        storage::PhoneReader reader; // what it may read: authorized(), once the body is there
        return request.route == http::Companion && phones_.findReader(request.keyId, reader);
    }
    if (request.route == http::Upload || request.route == http::Remove || keyChange) {
        return !receiving_ && !actions_.pending() && worker_.state().state != State::Verified &&
               !worker_.busy();
    }
    if (request.route == http::FilesData) {
        return files_.dataAllowed(request, now);
    }
    return true;
}
bool PhoneApi::authorized(const http::Request &request, const unsigned char hash[32],
                          const char *body) {
    storage::Phone phone;
    storage::PhoneReader reader;
    const unsigned char *key = phone.key;
    if (request.route == http::Pair) {
        if (!PhoneActions::parsePair(body, phone) || strcmp(phone.id, request.keyId)) {
            return false;
        }
    } else if (!(request.route == http::Status && actions_.candidate(request.keyId, phone, usb_)) &&
               !phones_.find(request.keyId, phone)) {
        // A reader key: its application's page, and nothing else.
        if (request.route != http::Companion || !phones_.findReader(request.keyId, reader) ||
            !body || strncmp(body, reader.app, strlen(reader.app)) ||
            strcmp(body + strlen(reader.app), "\n")) {
            return false;
        }
        key = reader.key;
    }
    unsigned char digest[32], signature[72];
    const size_t length = strlen(request.signature) / 2;
    return nbt_hex_decode(request.signature, signature, length) == 0 &&
           phoneRequestDigest(request.method == http::Get ? "GET" : "POST",
                              http::path(request.route), request.host, request.nonce,
                              request.contentLength, hash, digest, usb_) &&
           crypto::EcPublicKey::verify(key, core::Span<const uint8_t>(digest, 32),
                                       core::Span<const uint8_t>(signature, length));
}
core::Result<core::UniqueFd> PhoneApi::uploadStart() {
    if (receiving_) {
        return core::Result<core::UniqueFd>::failure(core::Status::error(EBUSY, "upload busy"));
    }
    if (nbt_fs_unlink(root_.legacy(), NBT_FS_PHONE_UPLOAD, "manager", NULL) && errno != ENOENT) {
        return core::Result<core::UniqueFd>::failure(
            core::Status::fromErrno("upload staging failed"));
    }
    core::Result<core::UniqueFd> fd =
        root_.open(NBT_FS_PHONE_UPLOAD, "manager", NULL, NBT_FS_CREATE);
    receiving_ = fd.ok();
    return fd;
}
void PhoneApi::uploadAbort() {
    receiving_ = false;
    nbt_install_step(NBT_STEP_NONE, 0);
    (void)nbt_fs_unlink(root_.legacy(), NBT_FS_PHONE_UPLOAD, "manager", NULL);
}
int PhoneApi::finishUpload(const http::Request &request, uint64_t now, core::Span<char> out) {
    receiving_ = false;
    UpdateBatch &batch = worker_.state().batch;
    const bool batched = updateBatchTakes(batch, request.keyId, now);
    if (!batched && (batch.phase == BatchPhase::Receiving || batch.phase == BatchPhase::Review)) {
        worker_.batchEnd(); // another phone's package, or one after its time: the batch ends
    }
    if (!worker_.openSession(NULL, now).ok() ||
        nbt_fs_rename(root_.legacy(), NBT_FS_PHONE_UPLOAD, NBT_FS_SESSION_UPLOAD, "manager",
                      NULL)) {
        uploadAbort();
        return 409;
    }
    worker_.state().session.setUploaded(true);
    worker_.pageOpened();
    char closed[32];
    (void)actions_.local("PHONE CLOSE", now, core::Span<char>(closed, sizeof(closed)));
    actions_.uploaded(request.keyId, now);
    updateRunUpload(worker_.state().run, request.keyId, now);
    worker_.state().batch.uploading = batched;
    if (!worker_.uploadEnd(now).ok() || worker_.state().state == State::Failed) {
        return 400;
    }
    if (batched) { // checked on the worker's job, then kept (/v1/status: "staged")
        snprintf(out.data(), out.size(), "STATUS\t%s\t%s\n",
                 worker_.state().batch.uploading ? "waiting" : "staged", worker_.state().message);
        return 202;
    }
    // Verification runs on the worker's job (inline without a thread): until it
    // ends, "waiting"; /v1/status reports its outcome.
    const bool verified = worker_.state().state == State::Verified;
    snprintf(out.data(), out.size(), "STATUS\t%s\t%s\n", verified ? "verified" : "waiting",
             verified ? "Review and confirm on the car" : worker_.state().message);
    return 202;
}
int PhoneApi::logs(const http::Request &request, const char *body, uint64_t now, LogReply &reply) {
    if (request.route == http::AppIcon) {
        return phoneAppIcon(worker_, body, reply);
    }
    if (request.route == http::LogsApp) {
        return phoneAppLog(root_, body, reply);
    }
    if (request.route == http::CrashesRead) {
        return phoneCrashRead(root_, body, reply);
    }
    if (request.route == http::LogsManager) {
        return body[0] ? 400 : phoneManagerLog(root_, reply);
    }
    if (request.route != http::LogsSystem || body[0]) {
        return 400;
    }
    if (systemLog_) {
        return 409;
    }
    const int status = phoneSystemLogStart(now, reply);
    systemLog_ = status == 202;
    return status;
}
int PhoneApi::execute(const http::Request &request, const char *body, uint64_t now,
                      core::Span<char> out) {
    actions_.expire(now);
    files_.settle(actions_);
    switch (request.route) {
    case http::Nonce:
        snprintf(out.data(), out.size(), "%s\n", usb_ ? "NBT-REQ-USB-1" : "NBT-REQ-1");
        return 200;
    case http::Apps:
        if (!usb_) {
            (void)phones_.rememberWifi(request.keyId);
        }
        return phoneApplications(worker_, out);
    case http::SettingsRead:
    case http::SettingsSet:
        return phoneSettings(worker_, body, request.route == http::SettingsSet, out);
    case http::Autostart:
        return phoneAutostart(worker_, body, out);
    case http::Manager:
        return phoneManager(worker_, out);
    case http::SelfTest: // the door too: the report is only read
        return selfTestPhone(root_.legacy(), out.data(), out.size());
    case http::Theme: // the door too
        return phoneTheme(worker_, out);
    case http::Reader: // the door too: no prompt, the key can do less than the one that asks
        return phoneReader(phones_, request.keyId, body, out);
    case http::Pair:
        if (!usb_ && !bssid_[0]) {
            return 503;
        }
        return actions_.pair(request.keyId, request.nonce, body, now, out);
    case http::Remove:
        return actions_.remove(request.keyId, body, now, out);
    case http::Keys:
        return phoneDeveloperKeys(developers_, out);
    case http::KeysAdd:
        return actions_.addKey(request.keyId, body, now, out);
    case http::KeysRemove:
        return actions_.removeKey(request.keyId, body, now, out);
    case http::Status:
        return actions_.status(request.keyId, now, bssid_, host_, out);
    case http::Wake:
        return door_ ? phoneWake(phones_, wakePath_, wakeMs_, wakeToldMs_, now, out) : 404;
    case http::LogsClear: {
        const int status = phoneClearAppLog(root_, body);
        if (status == 200) {
            snprintf(out.data(), out.size(), "OK\n");
        }
        return status;
    }
    case http::FilesList:
        return files_.list(body, out);
    case http::FilesPut:
        return files_.put(request.keyId, body, now, out);
    case http::FilesRemove:
        return files_.remove(body, out);
    case http::CrashesList:
        return phoneCrashList(root_, body, out);
    case http::CrashesClear:
        return phoneCrashClear(root_, body, out);
    case http::Companion:
        return phoneCompanion(worker_, body, door_, now, out);
    case http::CompanionEvent:
        return phoneCompanionEvent(worker_, request.keyId, body, door_, now, out);
    default:
        return 400;
    }
}
void PhoneApi::usbDetached(uint64_t now) {
    nonces_.clearUsb();
    char reply[64];
    (void)actions_.local("PHONE DETACH", now, core::Span<char>(reply, sizeof(reply)));
}
bool PhoneApi::local(const char *command, uint64_t now, core::Span<char> out) {
    const bool ok = actions_.local(command, now, out);
    // Nothing to confirm, but a phone's file is arriving or its archive is
    // being unpacked: the GUI stays (it would close for idling, and the
    // launcher ends the worker with it; car, 0.36.0: 13 s into an archive).
    if (ok && !strcmp(command, "PHONE STATUS") && !strcmp(out.data(), "PHONE\tnone\n") &&
        (receiving_ || files_.receiving() || files_.unpacking())) {
        snprintf(out.data(), out.size(), "PHONE\tbusy\n");
    }
    return ok;
}
} // namespace worker
} // namespace nbt
