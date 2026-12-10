// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_API_HPP
#define NBT_WORKER_PHONE_API_HPP
#include "nbt/storage/phone_store.hpp"
#include "nbt/worker/http.hpp"
#include "nbt/worker/phone_actions.hpp"
#include "nbt/worker/phone_auth.hpp"
#include "nbt/worker/phone_files.hpp"
#include "nbt/worker/phone_logs.hpp"
namespace nbt {
namespace worker {
class Worker;
class PhoneApi {
public:
    explicit PhoneApi(Worker &worker);
    bool door() const {
        return door_;
    }
    bool initialize(bool door = false);
    /* The listener a request came through: its address and access point (BSSID). */
    void address(const char *host, const char *bssid, bool usb = false);
    bool begin(const http::Request &request, uint64_t now);
    bool authorized(const http::Request &request, const unsigned char hash[32], const char *body);
    int execute(const http::Request &request, const char *body, uint64_t now,
                core::Span<char> output);
    int finishUpload(const http::Request &request, uint64_t now, core::Span<char> output);
    /* The log routes, replied from files (phone_logs.hpp). The system log is
     * one at a time: systemLogDone ends the one started. */
    int logs(const http::Request &request, const char *body, uint64_t now, LogReply &reply);
    void systemLogDone() {
        systemLog_ = false;
    }
    core::Result<core::UniqueFd> uploadStart();
    void uploadAbort();
    /* A package is being received (STATUS state 7, PROTOCOL.md "Install progress"). */
    bool receiving() const {
        return receiving_;
    }
    /* A file's bytes (/v1/files/data, phone_files.hpp). */
    core::Result<core::UniqueFd> filesStart(const http::Request &request, uint64_t now) {
        return files_.dataStart(request, now);
    }
    /* An archive the car unpacks: OK now, its outcome through /v1/status. */
    int filesFinish(const http::Request &request, const unsigned char hash[32], uint64_t now,
                    core::Span<char> out) {
        const int status = files_.dataFinish(request, hash, out);
        if (status != 202) {
            return status;
        }
        actions_.working(request.keyId, "Unpacking the archive", now);
        return 200;
    }
    void filesAbort() {
        files_.dataAbort();
    }
    /* A phone's file is arriving: the GUI's USB import waits. */
    bool filesReceiving() const {
        return files_.receiving();
    }
    bool nextNonce(uint64_t now, char output[65]) {
        return nonces_.issue(now, output, usb_);
    }
    bool usbPairingOpen(uint64_t now) const {
        return actions_.canPair(now, true);
    }
    bool local(const char *command, uint64_t now, core::Span<char> output);
    void usbDetached(uint64_t now);
    /* A signed request was accepted: over Wi-Fi, the phone's link is Wi-Fi
     * for a while (phone_link.hpp). */
    void heard(uint64_t now);
    uint64_t wifiHeardMs() const {
        return heardMs_;
    }

private:
    Worker &worker_;
    storage::ManagedRoot &root_;
    storage::PhoneStore phones_;
    storage::DeveloperStore developers_;
    PhoneNonces nonces_;
    PhoneActions actions_;
    PhoneFiles files_;
    bool door_;
    bool usb_;
    bool receiving_;
    bool systemLog_;
    uint64_t wakeMs_;
    uint64_t wakeToldMs_; // a refusal of that wake first told to the phone
    uint64_t heardMs_, heardKeptMs_;
    char bssid_[18];
    char host_[128];
    char wakePath_[1024];
    char heardPath_[1024];
};
} // namespace worker
} // namespace nbt
#endif
