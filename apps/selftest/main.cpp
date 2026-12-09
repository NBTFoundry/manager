// SPDX-License-Identifier: MPL-2.0
// NBT Manager's self test application (docs/self-test.md), bundled with each
// release in three forms (apps/selftest/selftest.mk): a native program, a
// guest and a module. Each checks what the manager gives it and writes its
// report for the manager; the module (NBT_SELFTEST_INTERACTIVE) also plays a
// rising tone and asks for a turn and a push of the controller, a tap and a
// swipe. All of them show colour bars, which the driver is asked about, on the
// SDK's UI kit in the manager's look and language, and publish a phone page
// with a button the phone app presses when taking part.
#include "probes.hpp"
#include "report.hpp"
#include "view.hpp"

#include "nbt/app/audio_pcm.hpp"
#include "nbt/app/clock.hpp"
#include "nbt/app/companion.hpp"
#include "nbt/app/lifecycle.hpp"
#include "nbt/app/log.hpp"
#include "nbt/ui/window.hpp"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* fonts/ (make selftest-text): the Chinese and Japanese characters of text/,
 * on the kit's Latin fonts. */
extern "C" const nbt_ui_font_set selftest_fonts;

#ifndef NBT_SELFTEST_FORM
#define NBT_SELFTEST_FORM "native"
#endif
#ifndef NBT_SELFTEST_CAPS
#define NBT_SELFTEST_CAPS "show,status"
#endif
#ifndef NBT_SELFTEST_INTERACTIVE
#define NBT_SELFTEST_INTERACTIVE 0
#endif
// The diagnostics channel and the phone page are descriptors of the process:
// the SDK has them for a native program only, so that form checks them.
#ifndef NBT_SELFTEST_CHANNELS
#define NBT_SELFTEST_CHANNELS 0
#endif
// The guest ends with the status NBT Manager takes for a crash (124 and above:
// its docs/self-test.md, `crash`), once its report is written: the manager
// then has a crash report to find. No signal, so no core file on the car.
#ifndef NBT_SELFTEST_CRASH
#define NBT_SELFTEST_CRASH 0
#endif

namespace {

using namespace selftest;

// The colour bars: long enough to be seen, and in the module for the whole
// tone (0.5 to 3.5 s). Once the report is written the application ends.
const uint64_t kBarsMs = NBT_SELFTEST_INTERACTIVE ? 4000 : 2000, kAskMs = 15000;

struct Controls {
    bool turned, pushed, back;
};

/* The controller and the touches as they came: the window turns them into
 * moves too (a drag to the right is BACK there), which the test has no use
 * for. */
class Inputs : public nbt::ui::InputObserver {
public:
    Inputs(Controls &controls, selftest::TouchProbe &touch, const nbt::ui::Window &window)
        : controls_(controls), touch_(touch), window_(window) {
    }
    void on_controller(const nbt_controller_wire_state &, const nbt::controller::Event &event) {
        controls_.turned = controls_.turned || event.rotation != 0;
        controls_.pushed = controls_.pushed || (event.pressed & NBT_CONTROLLER_PUSH);
        controls_.back = controls_.back || (event.pressed & NBT_CONTROLLER_BACK);
    }
    void on_touch(const nbt::touch::Event &event) {
        touch_.touched(event, window_.width());
    }

private:
    Controls &controls_;
    selftest::TouchProbe &touch_;
    const nbt::ui::Window &window_;
};

void beginTouch(Phase &phase, uint64_t &phaseAt, uint64_t now, Controls &controls,
                selftest::TouchProbe &touch) {
    controls.back = false;
    touch.reset();
    phase = kTouch;
    phaseAt = now;
}

/* A health check has nothing to test: the screens drawn once, off screen. */
int idle(nbt::app::Lifecycle &lifecycle) {
    nbt::ui::Window window;
    const nbt::ui::WindowConfig look = {"NBT Manager self test", 0, 0, false, &selftest_fonts, 0};
    if (window.open(lifecycle, look)) {
        drawScreens(window);
        window.close();
    }
    if (!lifecycle.send_ready()) {
        return 1;
    }
    while (!lifecycle.stopping()) {
        lifecycle.tick(nbt::app::monotonic_ms(), "Self test", NULL);
        usleep(200000);
    }
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    nbt::app::log_init("selftest");
    nbt::app::Lifecycle lifecycle;
    const int started = lifecycle.init(argc, argv);
    if (started != 0) {
        return started;
    }
    nbt::app::log_install_crash_handlers();
    if (!lifecycle.is_user_mode()) {
        return idle(lifecycle);
    }
    nbt::app::log_info("self test (%s), caps %s", NBT_SELFTEST_FORM, lifecycle.bridge_caps());
    Report report(NBT_SELFTEST_FORM);
    selftest::checkBridge(lifecycle, NBT_SELFTEST_CAPS, report);
    selftest::checkDenied(lifecycle, NBT_SELFTEST_CAPS, report);
    nbt::ui::Window window;
    const nbt::ui::WindowConfig look = {"NBT Manager self test", 0, 0, false, &selftest_fonts, 0};
    const bool shown = window.open(lifecycle, look);
    if (!shown) {
        report.set("screen", selftest::kFail, "no window");
    }
    if (!lifecycle.send_ready()) {
        return 1;
    }
    report.set("status", lifecycle.status_fd() >= 0 ? selftest::kPass : selftest::kFail,
               lifecycle.status_fd() >= 0 ? "written" : "not granted");
    selftest::checkFiles(lifecycle, report);
    uint64_t now = nbt::app::monotonic_ms();
    selftest::CarDataProbe carData;
    carData.start(now, report);
    selftest::DiagProbe diag;
    if (NBT_SELFTEST_CHANNELS) {
        diag.start(report);
    }
    nbt::app::AudioPcm audio;
    Sweep tone = {static_cast<unsigned>(nbt::app::kAudioDefaultRate), 0, 0};
    if (audio.open(nbt::app::kAudioDefaultRate, &sweep, &tone, NBT_SELFTEST_INTERACTIVE != 0)) {
        tone.rate = static_cast<unsigned>(audio.sample_rate());
        report.set("sound", selftest::kPass, "%s %d Hz",
                   getenv("NBT_AUDIO_MIXER") ? "mixer" : "device", audio.sample_rate());
    } else {
        report.set("sound", selftest::kFail, "no audio output");
    }
    // The phone page, in every form: a module's or guest's through the runner.
    nbt::app::Companion page;
    const bool paged = page.init();
    bool phoneAnswered = false;
    if (!paged) {
        report.set("phone", selftest::kFail, "not granted");
    }
    Controls controls = {false, false, false};
    selftest::TouchProbe touch;
    Inputs inputs(controls, touch, window);
    window.observe(&inputs);
    selftest::Screen screen;
    nbt::ui::Page shownPage;
    bool quit = false;
    const uint64_t start = now;
    uint64_t phaseAt = start, framesAt = 0;
    unsigned frames = 0;
    Phase phase = kBars;
    while (phase != kDone) {
        if (lifecycle.stopping() || quit) {
            if (NBT_SELFTEST_INTERACTIVE && !report.has("controller")) {
                report.set("controller", selftest::kSkip, "stopped");
            }
            if (NBT_SELFTEST_INTERACTIVE && !report.has("touch")) {
                report.set("touch", selftest::kSkip, "stopped");
            }
            if (NBT_SELFTEST_INTERACTIVE && !report.has("swipe")) {
                report.set("swipe", selftest::kSkip, "stopped");
            }
            break;
        }
        now = nbt::app::monotonic_ms();
        lifecycle.tick(now, "Self test", NULL);
        (void)lifecycle.consume_show_requested(); // always on screen: nothing to bring forward
        window.poll(now);
        for (nbt::ui::NavEvent event; window.next(now, &event);) {
            // BACK held long, or the desktop's window closed: the test ends there.
            quit = quit || window.handle(shownPage, event).kind == nbt::ui::Action::kQuit;
        }
        carData.poll(now, report);
        const bool diagDone = !NBT_SELFTEST_CHANNELS || diag.poll(report);
        if (paged) { // published at some frame: one failed write is no failure
            nbt::app::Companion::Event event;
            while (page.next(&event)) {
                if (!strcmp(event.id, kPhoneButton) && !phoneAnswered) {
                    phoneAnswered = true;
                    nbt::app::log_info("the phone answered the page");
                    report.set("phone", selftest::kPass, "published, the phone answered");
                }
            }
            showPage(page, phase, static_cast<unsigned>(phase) * 100u / kDone, phoneAnswered);
            if (page.publish() && !report.has("phone")) {
                report.set("phone", selftest::kPass, "published");
            }
        }
        if (phase == kBars && now - phaseAt >= kBarsMs) {
            framesAt = now - start;
            phase = NBT_SELFTEST_INTERACTIVE ? kTurn : kFinish;
            phaseAt = now;
        } else if ((phase == kTurn || phase == kPush) && controls.back) {
            report.set("controller", selftest::kSkip, "BACK pushed");
            beginTouch(phase, phaseAt, now, controls, touch);
        } else if (phase == kTurn && (controls.turned || now - phaseAt >= kAskMs)) {
            if (controls.turned) {
                phase = kPush;
                phaseAt = now;
            } else {
                report.set("controller", selftest::kFail, "no turn in 15 s");
                beginTouch(phase, phaseAt, now, controls, touch);
            }
        } else if (phase == kPush && (controls.pushed || now - phaseAt >= kAskMs)) {
            report.set("controller", controls.pushed ? selftest::kPass : selftest::kFail,
                       controls.pushed ? "turned and pushed" : "no push in 15 s");
            beginTouch(phase, phaseAt, now, controls, touch);
        } else if (phase == kTouch && touch.finish(now - phaseAt, kAskMs, lifecycle.touch_fd(),
                                                   controls.back, report)) {
            controls.back = false;
            touch.reset();
            phase = kSwipe;
            phaseAt = now;
        } else if (phase == kSwipe &&
                   touch.finishSwipe(now - phaseAt, kAskMs, controls.back, report)) {
            phase = kFinish;
        } else if (phase == kFinish && carData.done() && diagDone) {
            phase = kDone;
            phaseAt = now;
            if (!report.has("screen")) {
                const unsigned fps =
                    framesAt ? static_cast<unsigned>(frames * 1000u / framesAt) : 0;
                report.set("screen", fps ? selftest::kPass : selftest::kFail, "%u fps", fps);
            }
            if (paged && !report.has("phone")) {
                report.set("phone", selftest::kFail, "not published");
            }
            if (!report.write(lifecycle.data_dir())) {
                nbt::app::log_info("cannot write the report in %s", lifecycle.data_dir());
            }
        }
        if (shown) {
            const int crossing =
                phase == kBars ? static_cast<int>((now - phaseAt) * 1000 / kBarsMs) : -1;
            screen.fill(shownPage, phase, crossing, touch, report,
                        NBT_SELFTEST_CHANNELS && !diagDone &&
                                diag.step() < selftest::DiagProbe::steps()
                            ? diag.step() + 1
                            : 0);
            if (window.show(shownPage, now) && phase == kBars) {
                ++frames;
            }
        }
        // While the bars are shown, a frame each time the line moves on.
        window.wait(phase == kBars ? 16 : 50);
    }
    if (phase != kDone && !report.write(lifecycle.data_dir())) {
        nbt::app::log_info("cannot write the report in %s", lifecycle.data_dir());
    }
    nbt::app::log_info("self test (%s): %u passed, %u failed, %u skipped", NBT_SELFTEST_FORM,
                       static_cast<unsigned>(report.count(selftest::kPass)),
                       static_cast<unsigned>(report.count(selftest::kFail)),
                       static_cast<unsigned>(report.count(selftest::kSkip)));
    audio.close();
    window.observe(NULL);
    window.close();
    lifecycle.close_fds();
    if (NBT_SELFTEST_CRASH && phase == kDone) {
        nbt::app::log_info("ending with status 125 on purpose: the crash report check");
        return 125;
    }
    return 0;
}
