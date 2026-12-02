// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_HELD_TOUCH_HPP
#define NBT_PROCESS_HELD_TOUCH_HPP

/* The touch screen for an application that holds iDrive (capabilities `hold`
 * and `touch`, bridge 1.14; docs/app-bridge.md, "Touch input"): such an
 * application places its own surface, so the GUI is not there to forward its
 * touches. Its host does, on a thread of its own: while iDrive is held for it
 * (its request `hold` or `peek`, the plugin's answer `held`), it takes the
 * touch port (gui::TouchSocket), reads the touch controller's datagrams
 * (gui::TouchFrames) and sends each sample as a frame (nbt/touch/input.hpp) to
 * the application's touch channel. Otherwise iDrive has its touches. */

#include <pthread.h>
#include <stdint.h>

namespace nbt {
namespace process {

class HeldTouch {
public:
    HeldTouch();
    ~HeldTouch();
    /* For `app` under `root` (its touch channel, process::connectTouch). */
    bool start(const char *root, const char *app);
    /* From the host's loop: whether iDrive is held for the application now. */
    void setOwned(bool owned);
    void stop();

private:
    HeldTouch(const HeldTouch &);
    HeldTouch &operator=(const HeldTouch &);
    static void *entry(void *self);
    void run();

    pthread_t thread_;
    bool running_;
    volatile int owned_, stopping_;
    char root_[160];
    char app_[64];
};

} // namespace process
} // namespace nbt

#endif
