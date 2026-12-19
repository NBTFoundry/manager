// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_UPDATE_LEASE_HPP
#define NBT_GUI_UPDATE_LEASE_HPP

namespace nbt {
namespace gui {

/* Takes the launcher's lease (PROTOCOL.md, "--ready-fd", "--lease-fd"): a
 * shared lock on leaseFd, a regular file with one link, held for the GUI's
 * lifetime; neither descriptor passes to a child. 0 when taken or without a
 * launcher (readyFd < 0), -1 otherwise. */
int acquireUpdateLease(int readyFd, int leaseFd);

} // namespace gui
} // namespace nbt

#endif
