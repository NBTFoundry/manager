// SPDX-License-Identifier: MPL-2.0
/* Settings › App shortcuts (src/gui/shortcut_ui.cpp): iDrive's three App
 * shortcut entries (nbt/manager_settings.h) and the application each opens,
 * read with SHORTCUTS. Choosing an entry opens its page: No application, every
 * application (one on another entry says which; choosing it swaps the two),
 * then Move up and Move down; the three are written at once with SHORTCUTS SET.
 * Leaving after a change asks "Restart head unit?", which names the entries
 * after their applications (setup_ui.hpp). */
#ifndef NBT_GUI_SHORTCUT_UI_HPP
#define NBT_GUI_SHORTCUT_UI_HPP
#include "nbt/gui/ui_controller.hpp"
namespace nbt {
namespace gui {
bool shortcutPress(UiController &ui, Key key);
bool shortcutRequest(const UiController &ui, int kind, Request &request);
int shortcutReply(UiController &ui, int kind, const char *reply);
void shortcutView(const UiController &ui, UiView &view);
size_t shortcutItemCount(const UiController &ui);
/* The manager opened for an App shortcut whose application does not run
 * (shortcut_record.hpp, "start <app>"): once the list shows, it is started as
 * if chosen there, once (the record then says "taken"). */
void shortcutStartPoll(UiController &ui, uint64_t nowMs);
} // namespace gui
} // namespace nbt
#endif
