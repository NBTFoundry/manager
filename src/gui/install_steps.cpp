// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/text.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/install_progress.h"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {

/* The install screen (PROTOCOL.md "Install progress"): the whole install's bar,
 * then the step under way and its own. The steps: Download, Decompress, Move
 * and Test for an update; no Test for a new application (nothing to restore);
 * Download and Move for NBT Manager (its launcher does the rest once the GUI
 * ended); all four while the package arrives, before it is known. */
void installSteps(const UiController &ui, UiView *v) {
    const bool manager = !ui.receiving && !strcmp(ui.review.app, "manager");
    const bool fresh = !ui.receiving && !ui.review.installed[0];
    unsigned steps[NBT_STEPS], count = 0;
    steps[count++] = NBT_STEP_DOWNLOAD;
    if (!manager) {
        steps[count++] = NBT_STEP_DECOMPRESS;
    }
    steps[count++] = NBT_STEP_MOVE;
    if (!manager && !fresh) {
        steps[count++] = NBT_STEP_TEST;
    }
    unsigned index = 0;
    while (index + 1 < count && steps[index] != ui.installStep) {
        ++index;
    }
    if (steps[index] != ui.installStep) {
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
    const unsigned percent = ui.screen == Review || ui.screen == Result ? 100u
                             : ui.stepPercent > 100u                    ? 100u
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
