// SPDX-License-Identifier: MPL-2.0
/* Who the install screen is about (ui_view.hpp, install_draw.cpp). */
#include "nbt/gui/install_view.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/view_builder.hpp"
#include <string.h>
namespace nbt {
namespace gui {
void installIdentity(const UiController &ui, UiView &view) {
    // While it arrives: what its manifest says, with the installed
    // application's own icon and name. The package's come with its review.
    const WorkerStatus &of = ui.receiving ? ui.arriving : ui.review;
    if (!of.app[0]) {
        return;
    }
    view.installCard = true;
    view.installIcon = ui.receiving ? appIcon(of.app) : reviewIcon(of.digest);
    const char *name = appIconName(view.installIcon);
    const bool manager = !strcmp(of.app, "manager");
    ViewBuilder::formatText(view.installName, sizeof(view.installName), "%s",
                            manager   ? "NBT Manager"
                            : name[0] ? name
                                      : of.app);
    if (of.proposed[0]) { // none yet for a release still arriving
        if (of.installed[0]) {
            ViewBuilder::formatText(view.installVersion, sizeof(view.installVersion),
                                    "%s \xE2\x80\x93 %s", of.installed, of.proposed);
        } else {
            textf(view.installVersion, sizeof(view.installVersion), T_VERSION, of.proposed);
        }
    }
}
} // namespace gui
} // namespace nbt
