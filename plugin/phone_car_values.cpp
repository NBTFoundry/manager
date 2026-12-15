// SPDX-License-Identifier: MPL-2.0
/* The car data PhoneRuntime watches: speed, iDrive's screen, gear, park assist
 * and the calls, also offered to applications (car_data.hpp). */
#include "car_data.hpp"
#include "launcher_spawn.hpp"
#include "nbt/gui/app_return.hpp"
#include "nbt/log.h"
#include "phone_runtime.hpp"
namespace nbt {
namespace plugin {
/* Car data the phone's rule reads: subscribed, and asked for once a second. */
const PhoneRuntime::Watch PhoneRuntime::kWatch[PhoneRuntime::kWatched] = {
    {"driving.speedActual", &PhoneRuntime::onSpeed},
    {"hmi.graphicalContext", &PhoneRuntime::onContext},
    {"driving.gear", &PhoneRuntime::onGear},
    {"sensors.PDCStatus", &PhoneRuntime::onPdc},
    {"communication.callStatus0", &PhoneRuntime::onCall0},
    {"communication.callStatus1", &PhoneRuntime::onCall1},
};
bool PhoneRuntime::onSpeed(void *self, const bmw::BasicString<unsigned short> &value) {
    PhoneRuntime &runtime = *static_cast<PhoneRuntime *>(self);
    CarData::offer("driving.speedActual", value);
    char text[65];
    unsigned speed = 0;
    if (!gui::phoneCarText(value.data(), text, sizeof(text)) || !gui::phoneSpeed(text, speed)) {
        runtime.speedKnown = false;
        return true;
    }
    if (!runtime.speedKnown || speed != runtime.speed) {
        nbt_logf("phone wake speed %u", speed);
    }
    runtime.speed = speed;
    runtime.speedKnown = true;
    runtime.speedMs = nowMs();
    return true;
}
bool PhoneRuntime::onContext(void *self, const bmw::BasicString<unsigned short> &value) {
    PhoneRuntime &runtime = *static_cast<PhoneRuntime *>(self);
    CarData::offer("hmi.graphicalContext", value);
    char text[2049];
    const bool read = gui::phoneCarText(value.data(), text, sizeof(text));
    runtime.contextSafe = read && gui::phoneContextSafe(text);
    (void)gui::screenInfoRead(read ? text : NULL, runtime.screen); // nbt/gui/focus_loss.hpp
    runtime.context = runtime.screen.context;
    runtime.contextMs = nowMs();
    return true;
}
bool PhoneRuntime::onGear(void *self, const bmw::BasicString<unsigned short> &value) {
    CarData::offer("driving.gear", value);
    static_cast<PhoneRuntime *>(self)->carValue(value, "gear",
                                                static_cast<PhoneRuntime *>(self)->gear);
    return true;
}
bool PhoneRuntime::onPdc(void *self, const bmw::BasicString<unsigned short> &value) {
    CarData::offer("sensors.PDCStatus", value);
    static_cast<PhoneRuntime *>(self)->carValue(value, "PDCStatus",
                                                static_cast<PhoneRuntime *>(self)->pdc);
    return true;
}
bool PhoneRuntime::onCall0(void *self, const bmw::BasicString<unsigned short> &value) {
    CarData::offer("communication.callStatus0", value);
    static_cast<PhoneRuntime *>(self)->callValue(value, 0);
    return true;
}
bool PhoneRuntime::onCall1(void *self, const bmw::BasicString<unsigned short> &value) {
    CarData::offer("communication.callStatus1", value);
    static_cast<PhoneRuntime *>(self)->callValue(value, 1);
    return true;
}
void PhoneRuntime::callValue(const bmw::BasicString<unsigned short> &value, unsigned line) {
    char text[129];
    const bool active =
        gui::phoneCarText(value.data(), text, sizeof(text)) && gui::carCallActive(text);
    if (active != call[line]) {
        nbt_logf("call on line %u: %s", line, active ? "started" : "ended");
    }
    call[line] = active;
}
void PhoneRuntime::carValue(const bmw::BasicString<unsigned short> &value, const char *key,
                            int &into) {
    char text[65];
    unsigned number = 0;
    const int was = into;
    into =
        gui::phoneCarText(value.data(), text, sizeof(text)) && gui::phoneCarValue(text, key, number)
            ? static_cast<int>(number)
            : -1;
    if (into != was) {
        nbt_logf("phone wake %s %d", key, into);
    }
}
bool PhoneRuntime::carNeedsScreen() const {
    return screenNeed() != NULL;
}
const char *PhoneRuntime::screenNeed() const {
    return gui::phoneParking(gear, pdc)   ? "reverse or park assist"
           : context >= 0 && !contextSafe ? "a camera or pairing screen"
           : call[0] || call[1]           ? "a call"
                                          : NULL;
}
} // namespace plugin
} // namespace nbt
