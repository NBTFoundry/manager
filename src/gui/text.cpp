// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/text.hpp"

namespace nbt {
namespace gui {

static_assert(model::kLanguageCount == ui::kLanguages &&
                  static_cast<int>(model::LangZh) == ui::kChinese &&
                  static_cast<int>(model::LangJa) == ui::kJapanese &&
                  static_cast<int>(model::LangRu) == ui::kRussian &&
                  static_cast<int>(model::LangZhTw) == ui::kChineseTaiwan,
              "model::Language follows nbt::ui::Language");

model::Language currentLanguage() {
    return static_cast<model::Language>(ui::language());
}

void setCurrentLanguage(model::Language language) {
    if (model::languageCode(language)) {
        ui::set_language(static_cast<ui::Language>(language));
    }
}

const char *text(TextId id) {
    return tr(id);
}

const char *textIn(model::Language language, TextId id) {
    return ui::text_in(kTexts, static_cast<unsigned>(id), static_cast<ui::Language>(language));
}

void textf(char *out, size_t size, TextId id, const char *a, const char *b) {
    ui::textf(out, size, tr(id), a, b);
}

void utf8TrimEnd(char *s) {
    ui::utf8_trim_end(s);
}

size_t utf8Fit(const char *s, size_t max, size_t columns) {
    return ui::utf8_fit(s, max, columns);
}

} // namespace gui
} // namespace nbt
