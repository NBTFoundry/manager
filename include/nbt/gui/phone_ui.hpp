// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_PHONE_UI_HPP
#define NBT_GUI_PHONE_UI_HPP
#include "nbt/gui/ui_controller.hpp"
namespace nbt {
namespace gui {
/* Add Phone's rows for the Connection mode the manager's settings last
 * showed (unknown: every row; the worker still refuses a forbidden one).
 * A forbidden method, and Release USB without USB, are not offered. */
size_t pairMethodCount(const UiController &ui);
/* The row at `focus`: 0 USB, 1 Wi-Fi, 2 Release USB, 3 Back. */
int pairMethodAction(const UiController &ui, size_t focus);
/* "Connection is set to Wi-Fi only" for an ERR connection-<mode> reply;
 * false for any other reply. */
bool connectionModeMessage(const char *reply, char *out, size_t size);
/* The same line for Add Phone when a method is hidden; false when none is. */
bool connectionModeLine(const UiController &ui, char *out, size_t size);
bool phoneParseList(UiController &ui, const char *reply);
bool phoneParsePending(UiController &ui, const char *reply);
bool phonePress(UiController &ui, Key key);
bool phoneRequest(const UiController &ui, int kind, Request &request);
int phoneReply(UiController &ui, int kind, const char *reply, uint64_t now);
/* SESSION's reply (the Wi-Fi pairing session); -1: a protocol error. */
int sessionReply(UiController &ui, const char *reply, uint64_t now);
void phoneView(const UiController &ui, UiView &view);
} // namespace gui
} // namespace nbt
#endif
