// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/ric.hpp"
#include "nbt/process/guidance_body.hpp"

namespace nbt {
namespace kombi {
namespace {
using process::GuidanceBody;

// Reuse the text driver's model encoder. A picture has no named road,
// direction, ETA or route. See docs/pip-evidence.md for the field sources.
enum Step {
    CheckPicture,
    Picture,
    Prepare,
    Trip,
    Bands,
    Detail,
    Distance,
    Maneuver,
    Select,
    Publish,
    Show,
    Unlink
};
const Step start[] = {CheckPicture, Picture,  Prepare, Trip,    Bands, Detail,
                      Distance,     Maneuver, Select,  Publish, Show};
static_assert(sizeof(start) / sizeof(Step) == SetupCount &&
                  1 + GuidanceBody::EndCount == CancelCount,
              "Guidance command count");
const unsigned picture = 2u << 24;

unsigned encode(GuidanceBody &body, Step step) {
    switch (step) {
    case CheckPicture:
        body.word(picture);
        body.byte(2);
        return 2;
    case Picture:
        body.model(2, 3);
        body.half(800);
        body.half(480);
        body.byte(0);
        body.byte(1);
        return 3;
    case Prepare:
    case Show:
        body.state(step == Prepare ? 1 : 2);
        return 9;
    case Trip:
        // A type-17 update is necessary even with no destination. No
        // variable fields from the captured journeys are sent to the car.
        body.model(17, 1);
        body.scalar(0);
        body.half(0);
        body.string("");
        body.half(0xff);
        for (unsigned i = 0; i < 31; ++i) {
            body.byte(0);
        }
        return 9;
    case Bands:
        // One of the distance profiles observed alongside a linked picture.
        body.model(34, 5);
        body.scalar(10000);
        body.scalar(700);
        body.scalar(320);
        body.scalar(50);
        body.byte(0);
        body.word(UINT32_MAX);
        return 10;
    case Unlink:
    case Detail:
        // Reset the graphic reference on an owned stop. Otherwise the
        // next selection can keep the previous level and never arm capture.
        body.model(7, 6);
        body.byte(1);
        // Three empty words, the graphic reference at offset 35, seven
        // empty words and an absent optional reference.
        for (unsigned i = 0; i < 11; ++i) {
            body.word(i == 3 ? (step == Unlink ? UINT32_MAX : picture) : 0);
        }
        body.word(UINT32_MAX);
        return 11;
    case Distance:
        body.distance(0, "");
        return 10;
    case Maneuver:
        body.maneuver(0, true);
        return 10;
    case Select:
        body.maneuvers(true);
        return 12;
    case Publish:
        return 4;
    }
    return 0;
}
} // namespace

bool guidance(Command &out, uint32_t handle, bool stopping, unsigned index) {
    process::GuidanceBody body(handle);
    if (!handle) {
        if (stopping || index) {
            return false;
        }
        out.method = 1;
        body.string("BMW.IC.Guidance");
        body.string("ICGuidanceController");
        body.string("BMW AG");
        body.word(3);
        body.word(2);
        body.word(16);
    } else {
        if (handle == UINT32_MAX || index >= unsigned(stopping ? CancelCount : SetupCount)) {
            return false;
        }
        // Detach our picture before the same complete stop as typed guidance.
        const unsigned method = stopping && index ? body.end(index - 1)
                                                  : encode(body, stopping ? Unlink : start[index]);
        out.method = static_cast<uint16_t>(method);
    }
    if (!out.method || !body.complete() || body.size > sizeof(out.bytes)) {
        return false;
    }
    out.size = body.size;
    memcpy(out.bytes, body.bytes, out.size);
    return true;
}
} // namespace kombi
} // namespace nbt
