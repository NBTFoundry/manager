// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/install_view.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/view_builder.hpp"
#include <string.h>
namespace nbt {
namespace gui {
void installIdentity(const UiController &ui, UiView &view) {
    if (!ui.review.app[0] || ui.receiving) {
        return;
    }
    view.installCard = true;
    if (ui.screen == Progress) {
        view.spinAngle = static_cast<int>((ui.clockMs / 30u * 12u) % 360u);
    }
    view.installIcon = reviewIcon(ui.review.digest);
    const char *name = appIconName(view.installIcon);
    const bool manager = !strcmp(ui.review.app, "manager");
    ViewBuilder::formatText(view.installName, sizeof(view.installName), "%s",
                            manager   ? "NBT Manager"
                            : name[0] ? name
                                      : ui.review.app);
    textf(view.installVersion, sizeof(view.installVersion),
          ui.review.installed[0] ? T_VERSIONS : T_VERSION,
          ui.review.installed[0] ? ui.review.installed : ui.review.proposed, ui.review.proposed);
}
} // namespace gui
} // namespace nbt
