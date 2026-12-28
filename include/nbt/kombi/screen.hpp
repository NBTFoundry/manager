// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_KOMBI_SCREEN_HPP
#define NBT_KOMBI_SCREEN_HPP
#include "nbt/kombi/native.hpp"
#include "nbt/qnx_screen.h"
namespace nbt {
namespace kombi {
// One private Screen window, exclusively on the cluster output.
class Screen final : public Surface {
public:
    explicit Screen(Guard &state) : state_(state) {
    }
    bool create() override;
    bool show(uint8_t target, const uint8_t *pixels, size_t size) override;
    bool destroy() override;

private:
    Guard &state_;
    bool configure();
    bool verify() const;
    bool set(int key, int value);
    nbt_screen_context context_ = nullptr;
    nbt_screen_window window_ = nullptr;
    void *display_ = nullptr;
    bool visible_ = false;
    uint16_t counter_ = 0;
};
} // namespace kombi
} // namespace nbt
#endif
