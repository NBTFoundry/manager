// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/batch_ui.hpp"
#include "nbt/gui/text.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/install_progress.h"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {

/* The install screen (PROTOCOL.md "Install progress"): the whole install's bar,
 * then the step under way and its own. The steps: Download, Decompress and
 * Test for an update; no Test for a new application (nothing to restore);
 * Download and Move for NBT Manager (its launcher does the rest once the GUI
 * ended); an update's three while the package arrives, before it is known.
 * An application's Move takes no time to speak of: it ends its Decompress. */
void installSteps(const UiController &ui, UiView *v) {
    if (batchSteps(ui, v)) { // "Update all": one bar for every package
        return;
    }
    // A package still arriving: by what it says it is, once it does; an
    // update's steps until then.
    const WorkerStatus &of = ui.receiving ? ui.arriving : ui.review;
    const bool known = !ui.receiving || of.app[0];
    const bool manager = known && !strcmp(of.app, "manager");
    const bool fresh = known && !of.installed[0];
    unsigned steps[NBT_STEPS], count = 0;
    steps[count++] = NBT_STEP_DOWNLOAD;
    if (!manager) {
        steps[count++] = NBT_STEP_DECOMPRESS;
    }
    if (manager) {
        steps[count++] = NBT_STEP_MOVE;
    } else if (!fresh) {
        steps[count++] = NBT_STEP_TEST;
    }
    const bool moving = !manager && ui.installStep == NBT_STEP_MOVE;
    const unsigned step = moving ? NBT_STEP_DECOMPRESS : ui.installStep;
    unsigned index = 0;
    while (index + 1 < count && steps[index] != step) {
        ++index;
    }
    if (steps[index] != step) {
        index = 0;
    }
    static const TextId kNames[NBT_STEPS] = {T_STEP_DOWNLOAD, T_STEP_DECOMPRESS, T_STEP_MOVE,
                                             T_STEP_TEST};
    if (ui.screen == Review) {
        index = 0;
    }
    if (ui.screen == Result) {
        index = count - 1;
    }
    const unsigned percent = ui.screen == Review || ui.screen == Result || moving ? 100u
                             : ui.stepPercent > 100u                              ? 100u
                                                                                  : ui.stepPercent;
    v->installCount = count;
    v->installIndex = index;
    for (unsigned i = 0; i < count; ++i) {
        v->installSteps[i] = steps[i];
    }
    char position[16];
    snprintf(position, sizeof(position), "%u/%u", index + 1, count);
    v->progress = static_cast<int>((index * 100u + percent) / count);
    v->stepProgress = static_cast<int>(percent);
    textf(v->stepLabel, sizeof(v->stepLabel), T_STEP_LABEL, text(kNames[steps[index] - 1]),
          position);
}

} // namespace gui
} // namespace nbt
