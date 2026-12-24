// SPDX-License-Identifier: MPL-2.0
/* The menu redrawn in part: after each change the renderer draws only what
 * changed, and the frame must equal the same view drawn whole, with every
 * pixel that changed inside the area it reports. The window then copies only
 * that area into the buffer Screen does not show (tests/fake_screen.c), and
 * what Screen shows must equal the frame. The QNX build (make vm-test) runs
 * the renderer's part in the QNX 6.5 VM: LVGL with NEON, as on the car,
 * where a misaligned access ends the program. */
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/frame.hpp"
#include "nbt/gui/screen_window.hpp"
#include "nbt/gui/text.hpp"
#include "nbt/gui/theme.hpp"
#include "nbt/gui/ui_renderer.hpp"
#include "nbt/gui/volume_osd.hpp"
#include "nbt/model/theme.hpp"
#include "nbt/ui/motion.hpp"
#include "nbt/ui/qr.hpp"
#include <lvgl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vector>

using namespace nbt::gui;
using nbt::ui::QrCode;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

namespace {

struct Step {
    const char *what;
    UiView view;
    bool qr;
};

UiView menu(int theme, size_t items) {
    UiView v = UiView();
    v.screen = Apps;
    v.theme = theme;
    v.progress = -1;
    v.modal.progress = -1;
    snprintf(v.title, sizeof(v.title), "NBT Manager");
    snprintf(v.lines[0], sizeof(v.lines[0]), "6 applications");
    v.lineCount = 1;
    for (size_t i = 0; i < items; ++i) {
        snprintf(v.items[i], sizeof(v.items[i]), "Application %u", static_cast<unsigned>(i));
        v.itemStyle[i] = i + 2 >= items ? ItemAction : ItemEntry;
    }
    v.itemCount = items;
    return v;
}

void appMenuSteps(int theme, std::vector<Step> &steps) {
    UiView v = menu(theme, 4);
    v.appViewSelector = v.appGrid = true;
    v.appTiles = 2;
    v.appIcons[0] = appIcon("android-auto");
    v.appActive[0] = true;
    snprintf(v.items[0], sizeof(v.items[0]), "Android Auto");
    snprintf(v.items[1], sizeof(v.items[1]), "Test");
    snprintf(v.lines[0], sizeof(v.lines[0]), "Android Auto · Connecting");
    snprintf(v.appControls, sizeof(v.appControls), "Hold knob to move · Hold OPTION to stop");
    steps.push_back(Step{"two full-height app tiles", v, false});
    v.appPicked = true;
    steps.push_back(Step{"running app picked up", v, false});
    v.appPicked = false;
    v.focus = v.appTiles;
    steps.push_back(Step{"settings cog focused", v, false});
    v.focus = v.appTiles + 1;
    steps.push_back(Step{"list switch focused", v, false});
    v.appGrid = false;
    steps.push_back(Step{"list view", v, false});
    v.appPicked = true;
    v.focus = 0;
    steps.push_back(Step{"list reorder", v, false});

    v = menu(theme, 11);
    v.appViewSelector = v.appGrid = true;
    v.appTiles = 9;
    v.appIcons[7] = appIcon("pcsx");
    snprintf(v.items[7], sizeof(v.items[7]), "PlayStation ReARMed with a long app name");
    v.focus = 7;
    steps.push_back(Step{"grid with an empty tile", v, false});
    v.appNameTick = 40;
    steps.push_back(Step{"grid label scrolling", v, false});
    v = menu(theme, 18);
    v.appViewSelector = v.appGrid = true;
    v.appTiles = 16;
    v.appIcons[15] = appIcon("snes9x");
    v.focus = 15;
    steps.push_back(Step{"grid scrolls at sixteen apps", v, false});
    v = menu(theme, kAppsMax + 2);
    v.appViewSelector = v.appGrid = true;
    v.appTiles = kAppsMax;
    v.focus = kAppsMax - 1;
    steps.push_back(Step{"grid with as many apps as fit", v, false});
}

void installSteps(int theme, std::vector<Step> &steps) {
    UiView v = menu(theme, 2);
    v.screen = Review;
    v.installCard = true;
    v.lineCount = 0;
    v.installCount = 4;
    for (unsigned i = 0; i < 4; ++i) {
        v.installSteps[i] = i + 1;
    }
    v.installIndex = 0;
    v.progress = 25;
    v.stepProgress = 100;
    strcpy(v.installName, "Diagnostics");
    strcpy(v.installVersion, "Installed: 0.7.0, new: 0.7.1");
    strcpy(v.items[0], "Cancel");
    strcpy(v.items[1], "Install");
    steps.push_back(Step{"install approval defaults to cancel", v, false});
    v.focus = 1;
    steps.push_back(Step{"install approval focused", v, false});
    v.lineCount = 5;
    for (size_t i = 0; i < v.lineCount; ++i) {
        strcpy(v.lines[i], "Permission notice remains visible");
    }
    steps.push_back(Step{"dense approval keeps permission notices visible", v, false});
    v.lineCount = 0;
    v.screen = Progress;
    v.itemCount = 0;
    v.focus = 0;
    v.progress = 66;
    v.stepProgress = 64;
    v.installIndex = 2;
    strcpy(v.stepLabel, "Move (3/4)");
    steps.push_back(Step{"install retains identity", v, false});
    v.progress = 70;
    v.stepProgress = 80;
    steps.push_back(Step{"install progress advances", v, false});
    v.screen = Result;
    v.itemCount = 1;
    strcpy(v.items[0], "OK");
    v.progress = v.stepProgress = 100;
    v.installIndex = 3;
    steps.push_back(Step{"install complete", v, false});
}

std::vector<Step> steps(int theme) {
    std::vector<Step> s;
    installSteps(theme, s);
    UiView v = menu(theme, 16);
    Step step = {"first", v, false};
    s.push_back(step);
    for (size_t i = 1; i < 16; ++i) { // down: the list scrolls near the end
        v.focus = i;
        step.what = "focus down";
        step.view = v;
        s.push_back(step);
    }
    for (size_t i = 16; i-- > 0;) {
        v.focus = i;
        step.what = "focus up";
        step.view = v;
        s.push_back(step);
    }
    v.focus = 15; // a jump: the wrap from the top
    step.what = "focus wraps";
    step.view = v;
    s.push_back(step);
    v.busy = 1;
    step.what = "busy";
    step.view = v;
    s.push_back(step);
    snprintf(v.title, sizeof(v.title), "A much longer title that does not fit beside the mark");
    step.what = "title";
    step.view = v;
    s.push_back(step);
    v.busy = 0;
    step.what = "not busy";
    step.view = v;
    s.push_back(step);
    snprintf(v.lines[0], sizeof(v.lines[0]), "Installing");
    step.what = "line";
    step.view = v;
    s.push_back(step);
    v.progress = 10;
    step.what = "progress shown";
    step.view = v;
    s.push_back(step);
    v.progress = 55;
    step.what = "progress";
    step.view = v;
    s.push_back(step);
    // The install screen's second bar: its step, named above it.
    snprintf(v.stepLabel, sizeof(v.stepLabel), "Decompress (2/4)");
    v.stepProgress = 20;
    step.what = "step bar shown";
    step.view = v;
    s.push_back(step);
    v.stepProgress = 70;
    step.what = "step progress";
    step.view = v;
    s.push_back(step);
    snprintf(v.stepLabel, sizeof(v.stepLabel), "Move (3/4)");
    v.stepProgress = 0;
    step.what = "next step";
    step.view = v;
    s.push_back(step);
    v.stepLabel[0] = 0;
    v.stepProgress = -1;
    step.what = "step bar hidden";
    step.view = v;
    s.push_back(step);
    snprintf(v.items[14], sizeof(v.items[14]), "Renamed");
    step.what = "item text";
    step.view = v;
    s.push_back(step);
    v.itemStyle[13] = ItemAction;
    step.what = "item style";
    step.view = v;
    s.push_back(step);
    v.modal.shown = 1;
    snprintf(v.modal.title, sizeof(v.modal.title), "Uninstall?");
    snprintf(v.modal.text, sizeof(v.modal.text), "Its files go too.");
    snprintf(v.modal.items[0], sizeof(v.modal.items[0]), "Uninstall");
    snprintf(v.modal.items[1], sizeof(v.modal.items[1]), "Cancel");
    v.modal.itemCount = 2;
    step.what = "dialog";
    step.view = v;
    s.push_back(step);
    v.modal.focus = 1;
    step.what = "dialog focus";
    step.view = v;
    s.push_back(step);
    v.focus = 3; // under the dialog
    step.what = "focus under the dialog";
    step.view = v;
    s.push_back(step);
    v.modal = Modal();
    v.modal.progress = -1;
    step.what = "dialog closed";
    step.view = v;
    s.push_back(step);
    v.itemCount = 4;
    v.focus = 2;
    step.what = "fewer items";
    step.view = v;
    s.push_back(step);
    v.progress = -1;
    step.what = "progress hidden";
    step.view = v;
    s.push_back(step);
    v.theme = (theme + 1) % static_cast<int>(nbt::model::kThemeCount);
    step.what = "theme";
    step.view = v;
    s.push_back(step);
    v.theme = theme;
    UiView pairing = menu(theme, 1);
    pairing.screen = Pairing;
    snprintf(pairing.title, sizeof(pairing.title), "Pair a phone");
    snprintf(pairing.code, sizeof(pairing.code), "123 456");
    step.what = "pairing";
    step.view = pairing;
    step.qr = true;
    s.push_back(step);
    pairing.busy = 1;
    step.what = "pairing busy";
    step.view = pairing;
    s.push_back(step);
    step.what = "menu again";
    step.view = v;
    step.qr = false;
    s.push_back(step);
    appMenuSteps(theme, s);
    return s;
}

bool inside(const Area &a, size_t x, size_t y) {
    return x >= a.x && x < a.x + a.width && y >= a.y && y < a.y + a.height;
}

/* Each step drawn in part, then whole: the same pixels, changes inside the area. */
void test_partial(size_t width, size_t height, int theme) {
    std::vector<unsigned char> pixels(width * height * 4), before, part;
    Frame frame = {pixels.data(), pixels.size(), width, height, width * 4};
    QrCode qr;
    const char link[] = "nbtmanager://pair?code=123456";
    CHECK(qr.encode(reinterpret_cast<const unsigned char *>(link), sizeof(link) - 1, -1));
    UiRenderer renderer;
    UiRenderer::invalidate();
    const std::vector<Step> all = steps(theme);
    size_t small = 0, moves = 0;
    for (size_t k = 0; k < all.size(); ++k) {
        const Step &s = all[k];
        before = pixels;
        Area changed = Area();
        CHECK(renderer.render(s.view, s.qr ? &qr : NULL, frame, &changed).ok());
        part = pixels;
        for (size_t y = 0; y < height; ++y) {
            for (size_t x = 0; x < width; ++x) {
                const size_t at = (y * width + x) * 4;
                if (memcmp(&before[at], &part[at], 4) && !inside(changed, x, y)) {
                    fprintf(stderr, "%zux%zu theme %d, %s: (%zu, %zu) changed outside the area\n",
                            width, height, theme, s.what, x, y);
                    exit(1);
                }
            }
        }
        UiRenderer::invalidate();
        Area whole = Area();
        CHECK(renderer.render(s.view, s.qr ? &qr : NULL, frame, &whole).ok());
        CHECK(whole.x == 0 && whole.y == 0 && whole.width == width && whole.height == height);
        if (part != pixels) {
            size_t differ = 0, fx = 0, fy = 0;
            for (size_t i = 0; i < pixels.size(); i += 4) {
                if (memcmp(&part[i], &pixels[i], 4)) {
                    fx = differ ? fx : (i / 4) % width;
                    fy = differ ? fy : (i / 4) / width;
                    ++differ;
                }
            }
            fprintf(
                stderr,
                "%zux%zu theme %d, %s: %zu pixels differ from a whole redraw, first (%zu, %zu)\n",
                width, height, theme, s.what, differ, fx, fy);
            exit(1);
        }
        if (getenv("REDRAW_DEBUG")) {
            fprintf(stderr, "%s: %zu,%zu %zux%zu\n", s.what, changed.x, changed.y, changed.width,
                    changed.height);
        }
        if (!strcmp(s.what, "focus down") || !strcmp(s.what, "focus up")) {
            ++moves;
            // Without a scroll: the row left, the row reached and the row
            // above it, whose rule shows or hides.
            small += changed.height <= 3 * static_cast<size_t>(UiRenderer::rowHeight());
        }
    }
    CHECK(moves > 20 && small >= 8);
}

#ifndef __QNXNTO__ // the window on tests/fake_screen.c: desktop builds only
/* What Screen shows after each post: the frame, from either buffer. */
void test_window(int buffers, size_t panelWidth, size_t panelHeight, int width, int height) {
    char dump[] = "/tmp/nbt-redraw-XXXXXX";
    const int fd = mkstemp(dump);
    CHECK(fd >= 0);
    close(fd);
    CHECK(!setenv("NBT_FAKE_SCREEN_DUMP", dump, 1));
    ScreenWindow window;
    CHECK(window
              .open(width, height, panelWidth ? 7 : 0, false, static_cast<int>(panelWidth),
                    static_cast<int>(panelHeight), 1, buffers)
              .ok());
    Frame &f = window.frame();
    const size_t tw = window.targetWidth(), th = window.targetHeight();
    const size_t scale = tw / f.width < th / f.height ? tw / f.width : th / f.height;
    const size_t ox = (tw - f.width * scale) / 2, oy = (th - f.height * scale) / 2;
    std::vector<unsigned char> shown(tw * th * 4);
    unsigned seed = 7;
    for (int k = 0; k < 40; ++k) {
        Area a = Area();
        if (k) {
            seed = seed * 1103515245u + 12345u;
            a.x = (seed >> 8) % f.width;
            a.y = (seed >> 4) % f.height;
            a.width = 1 + (seed >> 12) % (f.width - a.x);
            a.height = 1 + (seed >> 16) % (f.height - a.y);
        } else {
            a.width = f.width;
            a.height = f.height;
        }
        const uint32_t color = 0xff000000u | (seed & 0xffffffu);
        for (size_t y = a.y; y < a.y + a.height; ++y) {
            for (size_t x = a.x; x < a.x + a.width; ++x) {
                memcpy(f.pixels + y * f.stride + x * 4, &color, 4);
            }
        }
        CHECK(window.post(&a).ok());
        FILE *in = fopen(dump, "rb");
        CHECK(in && fread(shown.data(), 1, shown.size(), in) == shown.size() && !fclose(in));
        for (size_t y = 0; y < th; ++y) {
            for (size_t x = 0; x < tw; ++x) {
                const bool frameArea =
                    x >= ox && y >= oy && x < ox + f.width * scale && y < oy + f.height * scale;
                uint32_t want = 0, got;
                if (frameArea) {
                    memcpy(&want, f.pixels + ((y - oy) / scale) * f.stride + ((x - ox) / scale) * 4,
                           4);
                }
                memcpy(&got, &shown[(y * tw + x) * 4], 4);
                if (want != got) {
                    fprintf(stderr,
                            "window %d buffer(s), post %d: (%zu, %zu) shows %08x, not %08x\n",
                            buffers, k, x, y, got, want);
                    exit(1);
                }
            }
        }
    }
    Area none = Area();
    CHECK(window.post(&none).ok()); // nothing changed: nothing to do
    Area outside = {f.width - 1, 0, 2, 1};
    CHECK(!window.post(&outside).ok());
    window.close();
    unlink(dump);
    CHECK(!unsetenv("NBT_FAKE_SCREEN_DUMP"));
}
#endif

} // namespace

/* A digest of each step's frame drawn whole, all four bytes of each pixel:
 * the car's build (make vm-test, the QNX 6.5 VM) must print the desktop's.
 * 0.16.2's NEON blending left 0 in the fourth byte, which the car's
 * compositor takes for transparency: text and shades showed through. */
void print_digests() {
    for (int theme = 0; theme < static_cast<int>(nbt::model::kThemeCount); ++theme) {
        for (int size = 0; size < 2; ++size) {
            const size_t width = size ? 1440 : 720, height = size ? 540 : 270;
            std::vector<unsigned char> pixels(width * height * 4);
            Frame frame = {pixels.data(), pixels.size(), width, height, width * 4};
            QrCode qr;
            const char link[] = "nbtmanager://pair?code=123456";
            CHECK(qr.encode(reinterpret_cast<const unsigned char *>(link), sizeof(link) - 1, -1));
            const std::vector<Step> all = steps(theme);
            UiRenderer renderer;
            for (size_t k = 0; k < all.size(); ++k) {
                if (!all[k].view.appViewSelector && k % 6) {
                    continue;
                }
                UiRenderer::invalidate();
                CHECK(renderer.render(all[k].view, all[k].qr ? &qr : NULL, frame).ok());
                uint32_t h = 2166136261u;
                for (size_t i = 0; i < pixels.size(); ++i) {
                    h = (h ^ pixels[i]) * 16777619u;
                }
                printf("redraw-test: digest %zux%zu theme %d step %zu %08x\n", width, height, theme,
                       k, static_cast<unsigned>(h));
            }
        }
    }
}

/* Which levels the volume bar shows (crash-intake #38: twice at every
 * navigation announcement). */
static nbt_most_volume volumeAt(uint32_t sequence, int percent, uint64_t ms) {
    nbt_most_volume v;
    memset(&v, 0, sizeof(v));
    v.sequence = sequence;
    v.percent = percent;
    v.level_ms = ms;
    return v;
}

static void test_volume_intent(void) {
    const uint64_t wait = VolumeIntent::kSourceMs;
    /* The knob: no key seen, nothing else changing: shown once the window is over. */
    VolumeIntent knob;
    nbt_most_volume v = volumeAt(1, 30, 1000);
    CHECK(knob.level(v, false) == VolumeIntent::Wait && knob.waiting());
    CHECK(knob.wakeMs(1000) == wait && knob.poll(v, 1000 + wait - 1) == VolumeIntent::Wait);
    v = volumeAt(2, 31, 1080); /* a second step inside the window: the same deadline */
    CHECK(knob.level(v, false) == VolumeIntent::Wait && knob.wakeMs(1080) == wait - 80);
    CHECK(knob.poll(v, 1000 + wait) == VolumeIntent::Show && knob.percent() == 31);
    CHECK(!knob.waiting() && !knob.wakeMs(2000));
    v = volumeAt(3, 32, 1300); /* the bar up: the next steps at once */
    CHECK(knob.level(v, true) == VolumeIntent::Show && knob.percent() == 32);

    /* A steering-wheel key: at once, its status before or after the level. */
    VolumeIntent key;
    v = volumeAt(1, 40, 2006);
    v.key_ms = 2000;
    CHECK(key.level(v, false) == VolumeIntent::Show && !key.waiting());
    v = volumeAt(2, 41, 5000);
    v.key_ms = 2000; /* too long ago */
    CHECK(key.level(v, false) == VolumeIntent::Wait);
    v.key_ms = 5004;
    CHECK(key.poll(v, 5010) == VolumeIntent::Show && key.percent() == 41);
    v = volumeAt(3, 41, 5100);
    v.key_ms = 5090;
    v.resend = 1; /* at its maximum: the key, the bar */
    CHECK(key.level(v, false) == VolumeIntent::Show);

    /* An announcement: the prompt's floor (another source), then back. */
    VolumeIntent prompt;
    v = volumeAt(1, 25, 7000);
    v.other_source = 1;
    CHECK(prompt.level(v, false) == VolumeIntent::Ignore && !prompt.waiting());
    v = volumeAt(2, 20, 12000);
    v.other_source = 1;
    CHECK(prompt.level(v, false) == VolumeIntent::Ignore);
    v = volumeAt(3, 20, 13000);
    v.resend = 1; /* the same level resent */
    CHECK(prompt.level(v, false) == VolumeIntent::Ignore);
    CHECK(prompt.level(v, true) == VolumeIntent::Ignore);

    /* The same floor (an application's sound, a prompt): the audio connections
     * change ~70 ms after the level, or just before it. */
    VolumeIntent table;
    v = volumeAt(1, 18, 20000);
    CHECK(table.level(v, false) == VolumeIntent::Wait);
    CHECK(table.poll(v, 20050) == VolumeIntent::Wait);
    v.source_ms = 20070;
    CHECK(table.poll(v, 20070) == VolumeIntent::Ignore && !table.waiting());
    CHECK(table.poll(v, 20400) == VolumeIntent::Wait); /* nothing waits */
    v = volumeAt(2, 22, 30000);
    v.source_ms = 30000 - wait;
    CHECK(table.level(v, false) == VolumeIntent::Wait);
    CHECK(table.poll(v, 30000) == VolumeIntent::Ignore);
    v = volumeAt(3, 23, 31000);
    v.source_ms = 30000 - wait - 1; /* older than the window: the knob */
    CHECK(table.level(v, false) == VolumeIntent::Wait);
    CHECK(table.poll(v, 31000 + wait) == VolumeIntent::Show && table.percent() == 23);
}

#if NBT_WAL_DISPLAY
/* The original NBT's bar, blended over the menu's own pixels (volume_osd_wal.cpp): nothing
 * outside it changes, nothing at all when it does not show, the fourth byte kept. */
static void test_pill_blend(void) {
    VolumePill pill;
    CHECK(pill.draw(40, 0, 2));
    std::vector<unsigned char> pixels(640 * 200 * 4, 0x40);
    Frame frame = {pixels.data(), pixels.size(), 640, 200, 640 * 4};
    CHECK(pill.blend(frame, 20, 30, 0));
    CHECK(std::vector<unsigned char>(pixels.size(), 0x40) == pixels);
    CHECK(pill.blend(frame, 20, 30, 256));
    size_t changed = 0, outside = 0;
    for (size_t y = 0; y < frame.height; ++y) {
        for (size_t x = 0; x < frame.width; ++x) {
            const unsigned char *p = &pixels[y * frame.stride + x * 4];
            const bool in = x >= 20 && x < 20 + pill.width() && y >= 30 && y < 30 + pill.height();
            const bool differs = p[0] != 0x40 || p[1] != 0x40 || p[2] != 0x40;
            changed += in && differs;
            outside += !in && differs;
            CHECK(p[3] == 0x40);
        }
    }
    CHECK(changed > pill.width() * pill.height() / 2 && outside == 0);
    CHECK(!pill.blend(frame, 640 - pill.width() + 1, 0, 256));
}
#endif

// Whether a label under `parent` was cut to its width.
static bool cut(lv_obj_t *parent) {
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
        lv_obj_t *child = lv_obj_get_child(parent, static_cast<int32_t>(i));
        if (lv_obj_check_type(child, &lv_label_class) && strstr(lv_label_get_text(child), "...")) {
            fprintf(stderr, "cut: %s\n", lv_label_get_text(child));
            return true;
        }
        if (cut(child)) {
            return true;
        }
    }
    return false;
}
/* The install card's buttons and the application page's hint show whole in
 * every language (Japanese "Install" and the Italian hint were cut). */
static void test_nothing_is_cut() {
    for (int language = 0; language < static_cast<int>(nbt::model::kLanguageCount); ++language) {
        setCurrentLanguage(static_cast<nbt::model::Language>(language));
        std::vector<Step> all;
        installSteps(0, all);
        UiView card = all[0].view;
        snprintf(card.items[0], sizeof(card.items[0]), "%s", text(T_CANCEL));
        snprintf(card.items[1], sizeof(card.items[1]), "%s", text(T_INSTALL));
        card.installVersion[0] = 0;
        std::vector<Step> apps;
        appMenuSteps(0, apps);
        UiView page = apps[0].view;
        snprintf(page.items[0], sizeof(page.items[0]), "media-player");
        snprintf(page.lines[0], sizeof(page.lines[0]), "media-player · %s", text(T_RUNNING));
        snprintf(page.appControls, sizeof(page.appControls), "%s", text(T_APP_HOLD_HINT));
        const UiView *const views[] = {&card, &page};
        for (const UiView *view : views) {
            std::vector<unsigned char> pixels(1440 * 540 * 4);
            Frame frame = {pixels.data(), pixels.size(), 1440, 540, 1440 * 4};
            UiRenderer renderer;
            UiRenderer::invalidate();
            Area whole = Area();
            CHECK(renderer.render(*view, NULL, frame, &whole).ok());
            CHECK(!cut(lv_screen_active()));
        }
    }
    setCurrentLanguage(nbt::model::LangEn);
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--digests")) {
        print_digests();
        return 0;
    }
    for (int theme = 0; theme < static_cast<int>(nbt::model::kThemeCount); ++theme) {
        test_partial(720, 270, theme);
        test_partial(1440, 540, theme);
    }
    setCurrentLanguage(nbt::model::LangJa); // other fonts: a layout change, then parts again
    test_partial(1440, 540, 0);
    setCurrentLanguage(nbt::model::LangEn);
#ifndef __QNXNTO__
    test_window(2, 0, 0, 640, 240);
    test_window(1, 0, 0, 640, 240);
    test_window(2, 1440, 540, 720, 270);                  // a frame twice its size on the panel
    CHECK(!setenv("NBT_FAKE_SCREEN_ONE_BUFFER", "1", 1)); // Screen refuses two: one, as before
    test_window(2, 0, 0, 640, 240);
    CHECK(!unsetenv("NBT_FAKE_SCREEN_ONE_BUFFER"));
    VolumeOsd osd;
    osd.onVolume(40, 1000);
    nbt::ui::set_motion(false);
    CHECK(osd.level(1010) == 256u && osd.level(2400) == 0u);
    nbt::ui::set_motion(true);
    CHECK(osd.level(1010) < 256u && osd.level(2410) > 0u);
#endif
    test_nothing_is_cut();
    test_volume_intent();
#if NBT_WAL_DISPLAY
    test_pill_blend();
#endif
    puts("redraw-test: OK");
    return 0;
}
