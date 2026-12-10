// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_BATCH_UI_HPP
#define NBT_GUI_BATCH_UI_HPP
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/ui_view.hpp"
namespace nbt {
namespace gui {
/* A phone's "Update all" batch on the car screen (PROTOCOL.md "Update
 * batches"): one review listing every package, then each install in turn. */

/* `s` is a batch's review: its list is read (BATCH) and shown. */
bool batchReviewStatus(const WorkerStatus &s);
void enterBatchReview(UiController &ui, const WorkerStatus &s);
/* One screen while the batch's packages arrive: which one, of how many. */
void batchReceiving(UiController &ui, const WorkerStatus &s);
/* The screen's bars for the whole batch, its two phases (receive, install);
 * false outside a batch. */
bool batchSteps(const UiController &ui, UiView *v);
/* The install screen while the batch installs, then its outcome. */
void batchProgress(UiController &ui, const WorkerStatus &s);
/* A key on the batch's review: Cancel, Install all, its rows inert. */
int batchReviewPress(UiController &ui, Key key);
/* The review: what each package brings, what was left out, Cancel, Install all. */
void batchReviewView(const UiController &ui, UiView &view);
} // namespace gui
} // namespace nbt
#endif
