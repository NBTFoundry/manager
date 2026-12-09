// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_SELFTEST_PROBES_HPP
#define NBT_SELFTEST_PROBES_HPP

#include "report.hpp"

#include "nbt/app/car_data.hpp"
#include "nbt/app/diag.hpp"
#include "nbt/app/lifecycle.hpp"
#include "nbt/touch/input.hpp"

#include <pthread.h>
#include <stdint.h>

namespace selftest {

/* `bridge`: every capability in `declared` (the package's, comma separated)
 * granted, except `files`, which needs the hard disk (its own check). */
void checkBridge(const nbt::app::Lifecycle &lifecycle, const char *declared, Report &report);
/* `files`: the files folder listed; skipped without one. */
void checkFiles(const nbt::app::Lifecycle &lifecycle, Report &report);

/* `cardata`: a value of the speed or the outside temperature within 5 s. */
class CarDataProbe {
public:
    CarDataProbe() : started_(0), done_(false) {
    }
    void start(uint64_t nowMs, Report &report);
    void poll(uint64_t nowMs, Report &report);
    bool done() const {
        return done_;
    }

private:
    nbt::app::CarData data_;
    uint64_t started_;
    bool done_;
};

/* `denied`: nothing granted that the package did not declare (`declared`, as
 * for checkBridge), and no diagnostics channel without `diag`. */
void checkDenied(const nbt::app::Lifecycle &lifecycle, const char *declared, Report &report);

/* The diagnostics checks of the native program, on a thread of its own (a
 * request blocks up to its timeout), in this order:
 *   `policy`  a request outside the signed policy is refused by the manager;
 *   `diag`    the engine computer (DME, 0x12) answers a read of its active
 *             session (22 F186: nothing about the car or its owner), and by
 *             which path (the gateway or the head unit's MOST tunnel);
 *   `obd`     it answers OBD mode 01 (01 00, bridge 1.12);
 *   `codes`   it answers a fault code read (19 02 0D), the count only;
 *   `units`   which of the other units in the policy answer 22 F150;
 *   `headunit` the head unit (0x63) answers 22 F101, its software and
 *             hardware parts (BMW's standard identifier, not yet seen
 *             answered by this unit): the answer's size, and the answer
 *             itself in the log.
 * `obd` and `codes` are skipped when the engine computer did not answer. */
class DiagProbe {
public:
    enum { kUnits = 7, kIdentMax = 512 };
    DiagProbe();
    ~DiagProbe();
    void start(Report &report);
    /* True once the answers (or none) are in the report. */
    bool poll(Report &report);
    /* Requests answered so far and in all, for the screen. */
    unsigned step() const {
        return static_cast<unsigned>(__atomic_load_n(&step_, __ATOMIC_ACQUIRE));
    }
    static unsigned steps() {
        return 5 + kUnits;
    }

private:
    struct Outcome {
        nbt::app::Diag::Status status;
        uint8_t nrc;
    };
    DiagProbe(const DiagProbe &);
    DiagProbe &operator=(const DiagProbe &);
    static void *run(void *self);
    void ask();
    void reportHeadUnit(Report &report);
    nbt::app::Diag diag_;
    pthread_t thread_;
    bool running_, reported_;
    volatile int finished_, step_;
    Outcome policy_, engine_, obd_, codes_, headUnit_;
    nbt::app::Diag::Via via_, headUnitVia_;
    unsigned codeCount_;
    bool answered_[kUnits];
    uint8_t ident_[kIdentMax];
    size_t identSize_;
};

/* `touch`: a screen tap within `limitMs`, then `swipe`: a drag to the right
 * over a quarter of the screen's width (module). The touches come as they
 * came (nbt::ui::InputObserver), not as the moves they make. */
class TouchProbe {
public:
    TouchProbe()
        : down_(false), tapped_(false), active_(false), tapPassed_(false), x_(0), y_(0), downX_(0),
          travel_(0), width_(1280) {
    }
    void reset();
    /* A touch of the screen, `width` pixels wide. */
    void touched(const nbt::touch::Event &event, int width);
    bool finish(uint64_t elapsedMs, uint64_t limitMs, int fd, bool back, Report &report);
    /* The swipe; skipped at once when the tap did not pass. */
    bool finishSwipe(uint64_t elapsedMs, uint64_t limitMs, bool back, Report &report);
    bool active() const {
        return active_;
    }
    int x() const {
        return x_;
    }
    int y() const {
        return y_;
    }

private:
    bool down_, tapped_, active_, tapPassed_;
    int x_, y_, downX_, travel_, width_;
};

} // namespace selftest

#endif
