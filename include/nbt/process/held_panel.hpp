// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_HELD_PANEL_HPP
#define NBT_PROCESS_HELD_PANEL_HPP

/* The panel for an application that holds iDrive and lets the manager compose
 * its surfaces (capabilities `hold` and `panel`, bridge 1.17;
 * docs/app-bridge.md, "Panel"): its host, on a thread of its own, reads the
 * application's focus-hold request every 50 ms and composes layer 0x80000000
 * as it says (display::PanelComposer): `hold` shows the picture, `peek` puts
 * iDrive's favourites bar over it, `release` (or none) gives the panel back to
 * iDrive. The manager's own window keeps priority: while it is on the layer,
 * nothing is composed, and it is tried again each second. At the end iDrive
 * gets the panel back before the application stops. */

#include <pthread.h>

namespace nbt {
namespace process {

class HeldPanel {
public:
    HeldPanel();
    ~HeldPanel();
    /* For `app`, reading its request file `holdFd` (duplicated). */
    bool start(const char *app, int holdFd);
    void stop();

private:
    HeldPanel(const HeldPanel &);
    HeldPanel &operator=(const HeldPanel &);
    static void *entry(void *self);
    void run();

    pthread_t thread_;
    bool running_;
    volatile int stopping_;
    int fd_;
    char app_[64];
};

} // namespace process
} // namespace nbt

#endif
