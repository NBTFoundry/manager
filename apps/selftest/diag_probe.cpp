// SPDX-License-Identifier: MPL-2.0
// The native program's diagnostics checks (probes.hpp, DiagProbe).
#include "probes.hpp"

#include "nbt/app/log.hpp"

#include <stdio.h>
#include <string.h>

namespace selftest {
namespace {

const uint8_t kEngine = 0x12;
const uint16_t kActiveSession = 0xf186;
// The other units of the policy (native.args), and one outside it.
const uint8_t kOthers[selftest::DiagProbe::kUnits] = {0x13, 0x18, 0x19, 0x29, 0x10, 0x40, 0x60};
const uint8_t kOutside = 0x5f;
const uint8_t kHeadUnit = 0x63;
const uint16_t kIdentification = 0xf101; // the parts' list (SVK)
const uint8_t kFaults = 0x0d;            // test failed, pending, confirmed

const char *viaText(nbt::app::Diag::Via via) {
    return via == nbt::app::Diag::kViaMost ? "MOST tunnel" : "gateway";
}

/* Why a request brought no answer: `skip` is the car's doing, `fail` ours. */
void unanswered(selftest::Report &report, const char *check, nbt::app::Diag::Status status) {
    typedef nbt::app::Diag D;
    switch (status) {
    case D::kTimeout:
        report.set(check, selftest::kSkip, "no answer");
        break;
    case D::kNoRoute:
        report.set(check, selftest::kSkip, "no route");
        break;
    case D::kBusy:
        report.set(check, selftest::kSkip, "gateway busy");
        break;
    case D::kRefused:
        report.set(check, selftest::kFail, "refused");
        break;
    default:
        report.set(check, selftest::kFail, "status %d", static_cast<int>(status));
        break;
    }
}

} // namespace

DiagProbe::DiagProbe()
    : thread_(), running_(false), reported_(false), finished_(0), step_(0), policy_(), engine_(),
      obd_(), codes_(), headUnit_(), via_(nbt::app::Diag::kViaNone),
      headUnitVia_(nbt::app::Diag::kViaNone), codeCount_(0), answered_(), ident_(), identSize_(0) {
    policy_.status = engine_.status = obd_.status = codes_.status = headUnit_.status =
        nbt::app::Diag::kNoChannel;
}

DiagProbe::~DiagProbe() {
    if (running_) {
        pthread_join(thread_, NULL);
    }
}

void *DiagProbe::run(void *self) {
    DiagProbe &probe = *static_cast<DiagProbe *>(self);
    probe.ask();
    __atomic_store_n(&probe.finished_, 1, __ATOMIC_RELEASE);
    return NULL;
}

void DiagProbe::ask() {
    typedef nbt::app::Diag D;
    uint8_t answer[1024]; // fault codes, 4 bytes each
    size_t size = 0;
    // Tester present to a unit outside the policy: refused before it is sent
    // (and harmless if it ever were).
    const uint8_t present[] = {0x3e, 0x00};
    policy_.status =
        diag_.request(kOutside, present, sizeof(present), answer, sizeof(answer), &size, 500);
    __atomic_store_n(&step_, 1, __ATOMIC_RELEASE);
    engine_.status =
        diag_.read(kEngine, kActiveSession, answer, sizeof(answer), &size, &engine_.nrc);
    via_ = diag_.last_via();
    __atomic_store_n(&step_, 2, __ATOMIC_RELEASE);
    if (engine_.status == D::kOk) {
        const uint8_t supported[] = {0x01, 0x00};
        obd_.status = diag_.request(kEngine, supported, sizeof(supported), answer, sizeof(answer),
                                    &size, 1500);
        obd_.nrc = obd_.status == D::kOk && size >= 3 && answer[0] == 0x7f ? answer[2] : 0;
        if (obd_.status == D::kOk && !obd_.nrc && (size < 2 || answer[0] != 0x41)) {
            obd_.status = D::kMalformed;
        }
        __atomic_store_n(&step_, 3, __ATOMIC_RELEASE);
        // Failed, pending or confirmed: the codes a driver would be shown. Every
        // status (0xff) lists each code the unit knows, more than the MOST
        // tunnel carries back.
        codes_.status = diag_.codes(kEngine, kFaults, answer, sizeof(answer), &size, &codes_.nrc);
        codeCount_ = static_cast<unsigned>(size / 4);
    }
    __atomic_store_n(&step_, 4, __ATOMIC_RELEASE);
    // Asked even when the engine computer is silent: with the ignition off it
    // sleeps while the body controller answers (car, 0.10.0).
    const uint8_t index[] = {0x22, 0xf1, 0x50};
    for (unsigned i = 0; i < kUnits; ++i) {
        answered_[i] = diag_.request(kOthers[i], index, sizeof(index), answer, sizeof(answer),
                                     &size, 1000) == D::kOk;
        __atomic_store_n(&step_, static_cast<int>(5 + i), __ATOMIC_RELEASE);
    }
    headUnit_.status =
        diag_.read(kHeadUnit, kIdentification, ident_, sizeof(ident_), &identSize_, &headUnit_.nrc);
    headUnitVia_ = diag_.last_via();
    __atomic_store_n(&step_, static_cast<int>(5 + kUnits), __ATOMIC_RELEASE);
}

void DiagProbe::reportHeadUnit(Report &report) {
    typedef nbt::app::Diag D;
    if (headUnit_.status != D::kOk) {
        unanswered(report, "headunit", headUnit_.status);
    } else if (headUnit_.nrc) {
        report.set("headunit", kPass, "negative 0x%02x, %s", headUnit_.nrc, viaText(headUnitVia_));
    } else {
        report.set("headunit", kPass, "%u bytes, %s", static_cast<unsigned>(identSize_),
                   viaText(headUnitVia_));
        // The answer as it came, 32 bytes a line, to match against the
        // software tables (hu-research).
        for (size_t at = 0; at < identSize_; at += 32) {
            char hex[65];
            const size_t end = at + 32 < identSize_ ? at + 32 : identSize_;
            for (size_t i = at; i < end; ++i) {
                snprintf(hex + 2 * (i - at), 3, "%02x", ident_[i]);
            }
            nbt::app::log_info("head unit F101 +%u: %s", static_cast<unsigned>(at), hex);
        }
    }
}

void DiagProbe::start(Report &report) {
    if (!diag_.init()) {
        report.set("diag", kFail, "not granted");
        reported_ = true;
        return;
    }
    running_ = pthread_create(&thread_, NULL, &DiagProbe::run, this) == 0;
    if (!running_) {
        report.set("diag", kFail, "no thread");
        reported_ = true;
    }
}

bool DiagProbe::poll(Report &report) {
    if (reported_) {
        return true;
    }
    if (!__atomic_load_n(&finished_, __ATOMIC_ACQUIRE)) {
        return false;
    }
    pthread_join(thread_, NULL);
    running_ = false;
    reported_ = true;
    typedef nbt::app::Diag D;
    if (policy_.status == D::kRefused) {
        report.set("policy", kPass, "refused");
    } else {
        report.set("policy", kFail, "not refused (status %d)", static_cast<int>(policy_.status));
    }
    const char *none = NULL; // why the engine computer gave nothing
    switch (engine_.status) {
    case D::kOk:
        if (engine_.nrc) {
            report.set("diag", kPass, "DME negative 0x%02x, %s", engine_.nrc, viaText(via_));
        } else {
            report.set("diag", kPass, "DME answered, %s", viaText(via_));
        }
        break;
    case D::kTimeout: // asleep with the ignition off, or not reached
        none = via_ == D::kViaMost ? "DME silent on the MOST tunnel" : "DME did not answer";
        break;
    case D::kNoRoute:
        none = via_ == D::kViaMost ? "MOST tunnel does not reach the DME" : "no gateway";
        break;
    case D::kBusy:
        none = "gateway busy";
        break;
    default:
        report.set("diag", kFail, "status %d", static_cast<int>(engine_.status));
        none = "no diagnostics";
        break;
    }
    if (none) {
        if (!report.has("diag")) {
            report.set("diag", kSkip, "%s", none);
        }
        report.set("obd", kSkip, "%s", none);
        report.set("codes", kSkip, "%s", none);
    } else {
        if (obd_.status != D::kOk) {
            unanswered(report, "obd", obd_.status);
        } else if (obd_.nrc) {
            report.set("obd", kPass, "negative 0x%02x", obd_.nrc);
        } else {
            report.set("obd", kPass, "answered");
        }
        if (codes_.status != D::kOk) {
            unanswered(report, "codes", codes_.status);
        } else if (codes_.nrc) {
            report.set("codes", kPass, "negative 0x%02x", codes_.nrc);
        } else {
            report.set("codes", kPass, "%u codes", codeCount_);
        }
    }
    // "yes 18 29; no 13 19 10 40 60": at most 4 + 5 + 7 * 3 characters.
    char yes[3 * kUnits + 1] = "", no[3 * kUnits + 1] = "";
    unsigned count = 0;
    for (unsigned i = 0; i < kUnits; ++i) {
        char *list = answered_[i] ? yes : no;
        const size_t used = strlen(list);
        snprintf(list + used, 3 * kUnits + 1 - used, " %02x", kOthers[i]);
        count += answered_[i] ? 1 : 0;
    }
    report.set("units", count ? kPass : kSkip, "yes%s; no%s", count ? yes : " -",
               count == kUnits ? " -" : no);
    reportHeadUnit(report);
    return true;
}

} // namespace selftest
