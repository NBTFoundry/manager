// SPDX-License-Identifier: MPL-2.0
/* Renders the GUI view model with the SDK's UI kit (nbt/ui/renderer.hpp): the
 * view becomes a ui::Page, drawn by one PageRenderer straight into the
 * frame's pixels, which keep the last page; only what changed is drawn
 * again, so moving the focus redraws a few rows instead of the panel
 * (1440x540 on a car). The install card is the manager's own drawing on the
 * page (install_draw.cpp). */
#include "nbt/gui/ui_renderer.hpp"

#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/install_view.hpp"
#include "nbt/gui/status_draw.hpp"
#include "nbt/gui/text.hpp"
#include "nbt/ui/art.hpp"
#include "nbt/ui/draw.hpp"
#include "nbt/ui/fonts.hpp"
#include "nbt/ui/renderer.hpp"

#include <errno.h>
#include <stdio.h>

extern "C" const nbt_ui_font_set nbt_font; // src/gui/fonts (tools/make_fonts.py)

namespace nbt {
namespace gui {
namespace {

/* Made at the first use: no constructor runs at start-up. */
ui::PageRenderer &pages() {
    static ui::PageRenderer renderer;
    return renderer;
}
/* The last page's gear and tabs: the view's Settings and view selector items. */
struct HeaderItems {
    bool shown;
    size_t gearSlot, tabsSlot;
    size_t gearItem, tabsItem;
} header;

bool hasCustom(const UiView &v) {
    return v.installCard || v.screen == Status || v.screen == GamepadTest;
}

/* The view's items as the kit reads them: the applications with their
 * pictures and states, or the screen's rows. */
class ViewItems : public ui::Items {
public:
    explicit ViewItems(const UiView &view)
        : v_(view), count_(hasCustom(view) || view.confirmCard ? 0
                           : view.appViewSelector              ? view.appTiles
                                                               : view.itemCount) {
    }
    size_t count() const {
        return count_;
    }
    void get(size_t i, ui::Item &item) const {
        item = ui::Item();
        item.text = v_.items[i];
        item.style = v_.itemStyle[i] == ItemAction ? ui::kItemAction : ui::kItemEntry;
        item.flags = v_.itemFlags[i];
        item.value = v_.itemValue[i][0] ? v_.itemValue[i] : NULL;
        if (v_.appViewSelector && i < kAppsMax && v_.appActive[i]) {
            item.flags |= ui::kItemActive;
        }
        if (i == v_.focus && v_.appPicked) {
            item.flags |= ui::kItemPicked;
        }
        if (v_.appViewSelector && i < kAppsMax) {
            item.icon = appIconImage(v_.appIcons[i], v_.appGrid && ui::draw::density() == 2);
        }
    }

private:
    const UiView &v_;
    size_t count_;
};

int drawInstall(void *context, const ui::DrawContext &where) {
    return draw::installCard(where, *static_cast<const UiView *>(context));
}
int installHit(void *, int x, int y) {
    return draw::installItemAt(x, y);
}
int drawStatus(void *context, const ui::DrawContext &where) {
    const UiView &v = *static_cast<const UiView *>(context);
    return v.screen == GamepadTest ? draw::gamepadCard(where, v) : draw::statusCard(where, v);
}
int statusHit(void *, int x, int y) {
    return draw::statusItemAt(x, y);
}

/* The picture a page shows by itself: a phone reaching the car while pairing,
 * the open box of a list with nothing in it. */
const ui::Art *pageArt(const UiView &v) {
    if (v.screen == Pairing) {
        return &ui::art::kPairing;
    }
    if (v.screen == Error) {
        return &ui::art::kFailure;
    }
    if (v.successArt) {
        return &ui::art::kSuccess;
    }
    // Nothing listed yet: no application, no phone, no file but Import.
    return (v.screen == Apps && v.appViewSelector && !v.appTiles) ||
                   (v.screen == Phones && !v.itemCount) ||
                   ((v.screen == Files || v.screen == UsbFiles) && v.itemCount <= 1)
               ? &ui::art::kEmpty
               : NULL;
}

void joinLines(const UiView &v, char *out, size_t size) {
    size_t used = 0;
    out[0] = 0;
    for (size_t i = 0; i < v.lineCount && i < kLines && used + 1 < size; ++i) {
        const int n = snprintf(out + used, size - used, "%s%s", used ? "\n" : "", v.lines[i]);
        if (n <= 0) {
            break;
        }
        used = used + static_cast<size_t>(n) < size ? used + static_cast<size_t>(n) : size - 1;
    }
}

/* The view as a page; `items`, `dialog`, `dialogText` and `custom` hold what it points to. */
void toPage(const UiView &v, const ViewItems &items, ui::Dialog &dialog, char *dialogText,
            size_t dialogTextSize, ui::Custom &custom, ui::Page &page) {
    header.shown = false;
    page.title = v.confirmCard ? "" : v.title;
    page.busy = v.busy != 0;
    page.line_count = hasCustom(v) || v.confirmCard  ? 0
                      : v.lineCount < ui::kPageLines ? v.lineCount
                                                     : ui::kPageLines;
    for (size_t i = 0; i < page.line_count; ++i) {
        page.lines[i] = v.lines[i];
    }
    page.aside = v.appControls[0] ? v.appControls : NULL;
    page.code = v.code[0] ? v.code : NULL;
    page.progress = v.installCard ? -1 : v.progress;
    page.step_label = v.stepLabel[0] ? v.stepLabel : NULL;
    page.step_progress = v.stepProgress;
    page.spinner = v.spinner != 0;
    page.picture = v.waitIcon ? appIconImage(v.waitIcon, ui::draw::density() == 2) : NULL;
    page.depth = v.depth;
    page.hold_ms = v.holdMs;
    page.hold_warn = v.holdWarn;
    page.countdown = v.countdown;
    page.toast = v.toast[0] ? v.toast : NULL;
    page.hint = v.hint[0] ? v.hint : NULL;
    page.art = pageArt(v);
    page.items = &items;
    page.list = v.appGrid ? ui::kListGrid : ui::kListRows;
    page.name_tick = v.appNameTick;
    page.theme = v.theme;
    page.focus = v.focus;
    page.header.link = v.phoneLink == PhoneLinkUsb    ? ui::kLinkUsb
                       : v.phoneLink == PhoneLinkWifi ? ui::kLinkWifi
                       : v.phoneLink == PhoneLinkNone ? ui::kLinkNone
                                                      : ui::kLinkHidden;
    if (v.appViewSelector) { // Settings and the view selector: the last two items
        page.header.gear = true;
        page.header.tabs[0] = text(T_APP_ICONS);
        page.header.tabs[1] = text(T_APP_LIST);
        page.header.tab_count = 2;
        page.header.tab = v.appGrid ? 0 : 1;
        header.shown = v.itemCount >= 2;
        header.gearSlot = page.gear_slot();
        header.tabsSlot = page.tabs_slot();
        header.gearItem = v.itemCount - 2;
        header.tabsItem = v.itemCount - 1;
        if (v.itemCount >= 2 && v.focus == v.itemCount - 2) {
            page.focus = page.gear_slot();
        } else if (v.itemCount >= 2 && v.focus == v.itemCount - 1) {
            page.focus = page.tabs_slot();
        }
    }
    if (v.modal.shown) {
        dialog.title = v.modal.title;
        dialog.text = v.modal.text;
        dialog.progress = v.modal.progress;
        dialog.item_count = v.modal.itemCount < kModalItems ? v.modal.itemCount : kModalItems;
        for (size_t i = 0; i < dialog.item_count; ++i) {
            dialog.items[i] = v.modal.items[i];
        }
        dialog.focus = v.modal.focus;
        page.dialog = &dialog;
    } else if (v.confirmCard) {
        joinLines(v, dialogText, dialogTextSize);
        dialog.title = v.title;
        dialog.text = dialogText;
        dialog.lines = 4;
        dialog.item_count = v.itemCount < ui::kDialogItems ? v.itemCount : ui::kDialogItems;
        for (size_t i = 0; i < dialog.item_count; ++i) {
            dialog.items[i] = v.items[i];
        }
        dialog.focus = v.focus;
        page.dialog = &dialog;
    }
    if (v.installCard) {
        custom.draw = drawInstall;
        custom.hit = installHit;
        custom.context = const_cast<UiView *>(&v);
        custom.key = draw::installCardKey(v);
        page.custom = &custom;
    } else if (v.screen == Status || v.screen == GamepadTest) {
        custom.draw = drawStatus;
        custom.hit = statusHit;
        custom.context = const_cast<UiView *>(&v);
        custom.key = draw::statusCardKey(v);
        page.custom = &custom;
    }
}

} // namespace

void UiRenderer::invalidate() {
    pages().invalidate();
}

int UiRenderer::itemAt(int x, int y) {
    const ui::Hit hit = pages().hit(x, y);
    if (header.shown && hit.kind == ui::Hit::kTab) { // the view that is not shown
        return static_cast<int>(header.tabsItem);
    }
    if (hit.kind != ui::Hit::kSlot) {
        return -1;
    }
    if (header.shown && hit.index == header.gearSlot) {
        return static_cast<int>(header.gearItem);
    }
    return header.shown && hit.index == header.tabsSlot ? static_cast<int>(header.tabsItem)
                                                        : static_cast<int>(hit.index);
}

UiRenderer::DialogHit UiRenderer::dialogAt(int x, int y, size_t &index) {
    const ui::Hit hit = pages().hit(x, y);
    if (hit.kind == ui::Hit::kDialogItem) {
        index = hit.index;
        return DialogItem;
    }
    return hit.kind == ui::Hit::kDialogOutside ? DialogOutside : DialogNone;
}

bool UiRenderer::inAppsStatusBand(int, int y, int frameHeight) {
    const int d = ui::draw::density();
    const int headerBottom = d * 42;
    const int bandBottom = d * 72;
    return y >= headerBottom && y <= bandBottom && y < frameHeight;
}

int UiRenderer::rowHeight() {
    return pages().row_height();
}

void UiRenderer::prepare(UiView &view, uint64_t now) {
    const ViewItems items(view);
    ui::Dialog dialog;
    char dialogText[kLines * (kTextMax + 1)];
    dialogText[0] = 0;
    ui::Custom custom = ui::Custom();
    ui::Page page;
    toPage(view, items, dialog, dialogText, sizeof(dialogText), custom, page);
    pages().animate(page, now);
    view.appNameTick = page.name_tick;
    view.motion = pages().motion_key();
}

core::Status UiRenderer::render(const UiView &view, const ui::QrCode *qr, Frame &frame,
                                Area *changed) {
    if (changed) {
        *changed = Area();
    }
    if (!frame.valid() || !view.valid() || (qr && (!qr->size() || qr->size() > ui::kQrMaxSize))) {
        return core::Status::error(EINVAL, "cannot render UI");
    }
    ui::use_fonts(&nbt_font);
    const ViewItems items(view);
    ui::Dialog dialog;
    char dialogText[kLines * (kTextMax + 1)];
    dialogText[0] = 0;
    ui::Custom custom = ui::Custom();
    ui::Page page;
    toPage(view, items, dialog, dialogText, sizeof(dialogText), custom, page);
    page.qr = qr;
    draw::resetInstallHits();
    draw::resetStatusHits();
    ui::Frame pixels = frame.kit();
    if (!pages().render(page, pixels, changed)) {
        return core::Status::error(EINVAL, "cannot render UI");
    }
    return core::Status();
}

} // namespace gui
} // namespace nbt
