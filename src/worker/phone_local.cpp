// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/phone_actions.hpp"
#include "nbt/worker/worker.hpp"
#include <stdio.h>
#include <string.h>
namespace nbt {
namespace worker {
bool PhoneActions::local(const char *command, uint64_t now, core::Span<char> out) {
    expire(now);
    if (!strcmp(command, "PHONE OPEN") || !strcmp(command, "PHONE OPEN USB")) {
        if (pendingDeadline_ || worker_.state().state == State::Verified ||
            worker_.state().state == State::Installing) {
            return false;
        }
        pairUsb_ = !strcmp(command, "PHONE OPEN USB");
        pairDeadline_ = now + (pairUsb_ ? 300000u : 60000u);
        snprintf(out.data(), out.size(), "OK\n");
        return true;
    }
    if (!strcmp(command, "PHONE DETACH")) {
        if (pairUsb_ && pendingDeadline_ && candidate_.id[0]) {
            clearPending();
            candidate_ = storage::Phone();
            strcpy(result_, "cancelled");
            strcpy(resultMessage_, "Phone disconnected; try again");
        }
        snprintf(out.data(), out.size(), "OK\n");
        return true;
    }
    if (!strcmp(command, "PHONE CLOSE")) {
        pairDeadline_ = 0;
        if (pendingDeadline_) {
            clearPending();
            strcpy(result_, "cancelled");
            strcpy(resultMessage_, "Rejected on the car");
        }
        snprintf(out.data(), out.size(), "OK\n");
        return true;
    }
    if (!strncmp(command, "PHONE YES ", 10) || !strncmp(command, "PHONE NO ", 9)) {
        const bool yes = command[6] == 'Y';
        if (!confirm(command + (yes ? 10 : 9), yes, now)) {
            return false;
        }
        snprintf(out.data(), out.size(), "OK %s\n", result_);
        return strcmp(result_, "failed") != 0;
    }
    if (!strcmp(command, "PHONE STATUS")) {
        storage::Phone phone;
        if (!pendingDeadline_) {
            snprintf(out.data(), out.size(), "PHONE\tnone\n");
        } else if (candidate_.id[0]) {
            snprintf(out.data(), out.size(), "PHONE\tpair\t%s\t%s\t%s\n", actionId_,
                     candidate_.name, pairUsb_ ? "usb" : code_);
        } else if ((keyCandidate_.id[0] || keyRemove_[0]) && phones_.find(owner_, phone)) {
            storage::Developer developer = keyCandidate_;
            char print[20];
            if (keyRemove_[0] && !developers_.find(keyRemove_, developer)) {
                return false;
            }
            storage::DeveloperStore::fingerprint(developer.id, print);
            snprintf(out.data(), out.size(), "PHONE\t%s\t%s\t%s\t%s\t%s\n",
                     keyRemove_[0] ? "unkey" : "key", actionId_, phone.name, developer.name, print);
        } else if (phones_.find(owner_, phone)) {
            snprintf(out.data(), out.size(), "PHONE\tremove\t%s\t%s\t%s\n", actionId_, phone.name,
                     pendingApp_);
        } else {
            return false;
        }
        return true;
    }
    return false;
}
} // namespace worker
} // namespace nbt
