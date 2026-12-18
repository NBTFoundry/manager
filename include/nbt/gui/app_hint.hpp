// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_APP_HINT_HPP
#define NBT_GUI_APP_HINT_HPP

#include "nbt/storage/managed_root.hpp"

namespace nbt {
namespace gui {

/* The application list says what OPTION and holding do the first kHintOpens
 * times it opens, then no longer: counts this opening in manager/app-hints
 * and tells whether the hint still shows. It shows when the count cannot be
 * read or kept. */
const unsigned kHintOpens = 5;
bool appHintDue(const storage::ManagedRoot &root);

} // namespace gui
} // namespace nbt

#endif
