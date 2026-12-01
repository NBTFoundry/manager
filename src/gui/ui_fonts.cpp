// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/ui_fonts.hpp"

/* Defined in C (src/gui/fonts/). */
extern "C" {
LV_FONT_DECLARE(nbt_font_latin_14)
LV_FONT_DECLARE(nbt_font_latin_18)
LV_FONT_DECLARE(nbt_font_latin_24)
LV_FONT_DECLARE(nbt_font_sc_14)
LV_FONT_DECLARE(nbt_font_sc_18)
LV_FONT_DECLARE(nbt_font_sc_24)
LV_FONT_DECLARE(nbt_font_jp_14)
LV_FONT_DECLARE(nbt_font_jp_18)
LV_FONT_DECLARE(nbt_font_jp_24)
LV_FONT_DECLARE(nbt_font_latin_28)
LV_FONT_DECLARE(nbt_font_latin_36)
LV_FONT_DECLARE(nbt_font_latin_48)
LV_FONT_DECLARE(nbt_font_sc_28)
LV_FONT_DECLARE(nbt_font_sc_36)
LV_FONT_DECLARE(nbt_font_sc_48)
LV_FONT_DECLARE(nbt_font_jp_28)
LV_FONT_DECLARE(nbt_font_jp_36)
LV_FONT_DECLARE(nbt_font_jp_48)
LV_FONT_DECLARE(nbt_font_code_96)
}

namespace nbt {
namespace gui {

UiFonts uiFonts(model::Language language, int density) {
    if (density >= 2) {
        const UiFonts sc = {&nbt_font_sc_48, &nbt_font_sc_28, &nbt_font_sc_36, &nbt_font_code_96};
        const UiFonts jp = {&nbt_font_jp_48, &nbt_font_jp_28, &nbt_font_jp_36, &nbt_font_code_96};
        const UiFonts latin = {&nbt_font_latin_48, &nbt_font_latin_28, &nbt_font_latin_36,
                               &nbt_font_code_96};
        return language == model::LangZh ? sc : language == model::LangJa ? jp : latin;
    }
    const UiFonts sc = {&nbt_font_sc_24, &nbt_font_sc_14, &nbt_font_sc_18, &lv_font_montserrat_48};
    const UiFonts jp = {&nbt_font_jp_24, &nbt_font_jp_14, &nbt_font_jp_18, &lv_font_montserrat_48};
    const UiFonts latin = {&nbt_font_latin_24, &nbt_font_latin_14, &nbt_font_latin_18,
                           &lv_font_montserrat_48};
    return language == model::LangZh ? sc : language == model::LangJa ? jp : latin;
}

} // namespace gui
} // namespace nbt
