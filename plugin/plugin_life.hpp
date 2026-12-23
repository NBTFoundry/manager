// SPDX-License-Identifier: MPL-2.0
/* How the plugin starts and stops within iDrive. */
#ifndef NBT_PLUGIN_PLUGIN_LIFE_HPP
#define NBT_PLUGIN_PLUGIN_LIFE_HPP

#include <stdint.h>

namespace nbt {
namespace plugin {

/* iDrive creates the plugin. */
void lifeBegin();
/* onInit: from here the start counts, and the manager's files are in place. False:
 * this start goes without the plugin's work, as iDrive did not survive the last ones
 * (nbt/storage/unit_storage.hpp). */
bool lifeOpen(uint64_t now);
/* Each poll: the start is proven after a while. */
void lifePoll(uint64_t now);
/* onFinalize, first: iDrive may call it on another thread than the app's, where
 * the poll and the callbacks run. They stop, or finish within half a second. */
void lifeFinish();

/* In the poll and in each callback, for as long as it runs. */
class Working {
public:
    Working();
    ~Working();
    bool stopped() const; // finalized: touch nothing

private:
    Working(const Working &);
    Working &operator=(const Working &);
};

} // namespace plugin
} // namespace nbt

#endif
