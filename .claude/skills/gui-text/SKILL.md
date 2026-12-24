---
name: gui-text
description: Add or change a text on NBT Manager's car screen or in the phone app, in all thirteen languages (en, fr, de, it, es, zh, ja, cs, pl, pt, ru, ko, zh-TW) - catalogs, generated C++, fonts for Chinese, Japanese and Korean, panel length limits. Use whenever user-facing wording changes.
---
<!-- SPDX-License-Identifier: MPL-2.0 -->
# Texts in thirteen languages

English, French, German, Italian, Spanish, Chinese (Simplified: zh, Taiwan's:
zh-TW), Japanese, Czech, Polish, Portuguese (Portugal's), Russian, Korean.
English is the fallback. Write every translation yourself: short, natural,
the same placeholders.

Never translate word for word (user, 2026-12-24): say what a car owner who
speaks the language would expect to read on this screen, even when the
sentence is built differently from the English one. Read it back alone,
without the English: does it make sense, and is it the word BMW, Android or
iOS uses there? Check the neighbouring texts for the term already in use:

| | Address | Terms |
| --- | --- | --- |
| fr | vous | unité multimédia, jumeler / jumelage |
| de | Sie | Apps, WLAN, iDrive-Controller |
| it | tu | unità multimediale, abbinare |
| es | tú | unidad multimedia, vincular |
| zh | 你 | 主机 or 车机 |
| ja | (です・ます) | スマートフォン, 車両, 承認 |

## Car screen (manager)

1. `src/gui/text/en.txt` defines the keys and their order (`key = text`;
   `{1}` and `{2}` are filled at run time). Every other catalog has exactly
   the same keys. The panel shows about 40 characters in a title and 70 in a
   line; it cuts the rest.
2. `python3 tools/gui_text.py` regenerates `include/nbt/gui/text_id.hpp` and
   `src/gui/text_tables.cpp` with the SDK's `tools/ui_text.py` (`../sdk`, or
   `NBT_SDK_DIR`); never edit those by hand. A `#@ max N` line in `en.txt`
   limits the texts after it to N bytes (120 by default).
3. Chinese, Japanese or Korean text changed: regenerate the fonts (needs Pillow and fontTools):
   ```sh
   python3 tools/make_fonts.py --montserrat <Montserrat-Medium.ttf> \
       --cjk /usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc
   ```
   Use the same font files `src/gui/fonts/glyphs.json` records under
   `sources` (SHA-256 and revision: Montserrat 9.000 from the master branch
   of github.com/JulietaUla/Montserrat, `fonts/ttf`: the v9.000 tag's file
   differs; Noto Sans CJK 2.004). Then
   `git diff --stat src/gui/fonts`: only the `sc`/`tc`/`jp`/`kr` fonts and
   `glyphs.json` change, unless Latin characters were added. The fonts
   hold the SDK kit's texts too (`make_fonts.py` runs the SDK's
   `make_ui_fonts.py`): regenerate after an `sdk.ref` bump that changed them.
4. `tests/test_gui_text.py` (part of `make test`) fails while the generated
   files or the fonts are stale.

## Phone app (mobile-app)

`src/i18n/<lang>.ts` (`zhTW.ts`) for the same languages; Czech, Polish and
Russian counts have a third form (`x.few`, the file's second export); `tests/i18n.test.ts` checks
that every language has every key.
