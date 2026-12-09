// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_GAMEPAD_INPUT_HPP
#define NBT_GUI_GAMEPAD_INPUT_HPP
#include "nbt/gamepad/input.hpp"
#include "nbt/gamepad/service.hpp"
#include "nbt/gui/ui_controller.hpp"
namespace nbt {
namespace gui {
class GamepadInput {
public:
    GamepadInput();
    void start(const char *root);
    bool poll(UiController &ui, uint64_t now, bool active);
    /* The panel may go to the application at once: the GUI keeps the pads
     * and the application's host relays them (gamepad/relay.hpp). */
    bool takeHandover();
    bool stop(unsigned waitMs = 0);
#ifdef NBT_TESTING
    void attachForTesting(int fd) {
        input_.reset(fd);
    }
#endif
    int fd() const {
        return input_.get();
    }
    /* The tested pad's latest state (the one last used, or the one still
     * plugged in), read whether or not the manager is shown. */
    const nbt_gamepad_wire_state &state() const;
    gamepad::Service::Report report() const {
        return service_.report();
    }
    /* The Status page's lines (each `size` bytes): the open pads, or why none
     * is; `second` the second pad, or one that failed next to an open one,
     * or ""; `detail` the step at which a plugged-in pad failed, or "". */
    static void describe(const gamepad::Service::Report &report, char *pad, char *second,
                         char *detail, size_t size);
    /* One open pad's line: numbered unless it is the first pad, alone. */
    static void describePad(const gamepad::Service::Report &report, unsigned pad, char *out,
                            size_t size);

private:
    struct Delivery {
        GamepadInput *self;
        UiController *ui;
        uint64_t now;
        bool changed;
    };
    static void receive(void *context, const nbt_gamepad_wire_state &state);
    bool apply(UiController &ui, const nbt_gamepad_wire_state &state, uint64_t now);
    nbt_fs fs_;
    core::UniqueFd input_;
    gamepad::Service service_;
    gamepad::Pads reader_; // the menus move with any pad (Pads::merged)
    gamepad::Navigation navigation_;
    unsigned tested_;
    bool active_, selecting_;
    bool optioning_ = false;
    bool pending_ = false;
};
} // namespace gui
} // namespace nbt
#endif
