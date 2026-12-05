// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/ui_renderer.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

using namespace nbt::gui;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                        \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

namespace {

struct Bounds {
    int left = 100000, right = -1;

    int center() const {
        CHECK(right >= left);
        return (left + right) / 2;
    }
};

void positions(UiController &ui, unsigned scale, Bounds (&bounds)[kItems]) {
    const unsigned width = 640 * scale, height = 240 * scale;
    std::vector<unsigned char> pixels(width * height * 4);
    Frame frame = {pixels.data(), pixels.size(), width, height, width * 4};
    UiView view;
    UiRenderer renderer;
    CHECK(ui.view(view).ok() && renderer.render(view, NULL, frame).ok());
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const int item = UiRenderer::itemAt(static_cast<int>(x), static_cast<int>(y));
            if (item >= 0) {
                Bounds &b = bounds[static_cast<size_t>(item)];
                const int at = static_cast<int>(x);
                b.left = at < b.left ? at : b.left;
                b.right = at > b.right ? at : b.right;
            }
        }
    }
}

void review(UiController &ui) {
    ui.go(Waiting);
    ui.queued = R_NONE;
    ui.outstanding = R_STATUS;
    CHECK(ui.reply("STATUS\t2\tclock\t-\t1.0.0\t0\t"
                   "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
                   "\tPackage verified",
                   1) == 0);
    CHECK(ui.screen == Review);
    Request background;
    CHECK(ui.nextRequest(1, background) == 1 && !strcmp(background.command, "PHONE STATUS"));
    CHECK(ui.reply("PHONE\tnone", 1) == 0 && !ui.inputBusy());
}

void install(unsigned scale) {
    UiController ui;
    review(ui);
    Bounds bounds[kItems];
    positions(ui, scale, bounds);
    UiView view;
    CHECK(ui.view(view).ok() && view.installCard);
    CHECK(!strcmp(view.items[ui.focus], "Cancel"));
    const size_t cancel = ui.focus;
    const int right = bounds[cancel].center();
    CHECK(ui.press(KeyUp) == 1); // counterclockwise moves left to Install
    CHECK(bounds[ui.focus].center() < right);
    CHECK(ui.view(view).ok() && !strcmp(view.items[ui.focus], "Install"));
    CHECK(ui.press(KeyUp) == 0); // clamp at the left edge
    CHECK(ui.press(KeyDown) == 1 && ui.focus == cancel);
    CHECK(ui.press(KeyDown) == 0); // clamp at the right edge
    CHECK(ui.press(KeySelect) == 1 && ui.queued == R_CANCEL);

    UiController confirm;
    review(confirm);
    CHECK(confirm.press(KeyUp) == 1 && confirm.press(KeySelect) == 1);
    CHECK(confirm.queued == R_APPROVE && confirm.screen == Progress);
}

void header(unsigned scale, bool icons, bool empty) {
    UiController ui;
    ui.appMenu.start(NULL);
    ui.outstanding = R_LIST;
    CHECK(ui.reply(empty ? "APPS\t0" : "APPS\t3\tclock\tdoom\ttest", 1) == 0);
    ui.queued = R_NONE;
    ui.go(Apps);
    if (!icons) {
        ui.focus = ui.appCount + 1;
        CHECK(ui.press(KeySelect) == 1 && !ui.appMenu.icons());
    }
    Bounds bounds[kItems];
    positions(ui, scale, bounds);
    const size_t a = ui.appCount, b = a + 1;
    const size_t left = bounds[a].center() < bounds[b].center() ? a : b;
    const size_t right = left == a ? b : a;
    ui.focus = left;
    CHECK(ui.press(KeyDown) == 1); // clockwise moves right to the cog
    CHECK(ui.focus == right && bounds[ui.focus].center() > bounds[left].center());
    CHECK(ui.press(KeyUp) == 1 && ui.focus == left);
    CHECK(ui.press(KeySelect) == 1 && ui.appMenu.icons() != icons);
    ui.focus = right;
    CHECK(ui.press(KeySelect) == 1 && ui.queued == R_SETTINGS);
    CHECK(!strcmp(ui.settingsApp, "manager"));
    ui.queued = R_NONE;
    if (!empty) {
        ui.focus = ui.appCount - 1;
        CHECK(ui.press(KeyDown) == 1 && ui.focus == left);
        ui.focus = left;
        CHECK(ui.press(KeyUp) == 1 && ui.focus == ui.appCount - 1);
        ui.focus = right;
        CHECK(ui.press(KeyDown) == 1 && ui.focus == 0);
        CHECK(ui.press(KeyUp) == 1 && ui.focus == right);
    }
}

} // namespace

int main(int argc, char **argv) {
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "install") && strcmp(argv[1], "header"))) {
        return 2;
    }
    for (unsigned scale = 1; scale <= 2; ++scale) {
        if (argc == 1 || !strcmp(argv[1], "install")) {
            install(scale);
        }
        if (argc == 1 || !strcmp(argv[1], "header")) {
            for (unsigned mode = 0; mode < 2; ++mode) {
                header(scale, mode != 0, true);
                header(scale, mode != 0, false);
            }
        }
    }
    puts("focus-order-test: OK");
}
