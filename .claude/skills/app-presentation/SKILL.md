---
name: app-presentation
description: Change NBT Manager app artwork, Icons/List views or installation review and progress layouts. Use for the app grid, reordering controls, package icon previews and install cards; package authoring uses port-package.
---
<!-- SPDX-License-Identifier: MPL-2.0 -->
# Application presentation

Read [App-owned presentation](../../../PROTOCOL.md#app-owned-presentation)
before changing package preview, installed artwork or the phone icon route.
The app repository owns artwork; the GUI reads signed installed assets or the
worker's verified-package preview. Keep app-specific artwork out of Manager's
compiled assets.

## Ownership and identity

- `tools/presentation.py` validates packaging inputs. Runtime package parsing
  lives in `src/package/presentation.cpp`; storage preview read/write code is in
  `src/storage/presentation*.cpp`. Keep previews bound to the verified package
  SHA-256 and installed artwork caches keyed by the active assets digest.
  Optional presentation preserves the existing package trust and local approval.
- `src/gui/app_icons.cpp` owns the bounded decoded cache and letter fallback.
  The pinned LVGL LodePNG fork returns an owned `lv_draw_buf_t` through its
  byte-pointer result: use its `data` pixels and `lv_draw_buf_destroy` cleanup.
  Preserve decoder allocation limits and repeat-decode/cache-eviction coverage.
- `/v1/apps/icon` returns only the reserved installed PNG for the requested
  app/sequence. Retain the documented size bound and missing, stale and invalid
  request responses. Phone caching and catalog lookup use app-catalog.

## Views and controls

Keep the current interaction contract unless the requested design changes it:

- Icons and List share the saved order and controller keys: hold the push to
  pick up, turn to move, push to place, BACK to cancel. OPTION opens app
  settings; holding OPTION stops the app. **Reset apps order** belongs at the
  root of Manager settings and restores ascending alphabetical order.
- Clockwise follows the visible left-to-right order of header controls and
  installation buttons; counterclockwise goes left. Keep semantic item ids and
  Cancel's default focus when changing navigation, and test against rendered
  hit areas (`tests/test_focus_order.cpp`).
- The grid fills up to five columns per row on wide panels (three columns on
  800×480 at density 2): six apps use a row of five and a second row with one
  app. Small counts cap tile width and single-row height so one to three apps do
  not stretch across the screen. Empty grid cells are left blank. Icons are 48
  units (cached at 48 and 96 pixels, `app_icons.cpp`) in both Icons and List
  views; a name too long for its tile takes the smaller font, then scrolls while
  focused. Running activity uses a green body and a top-right green dot badge
  (bordered white when focused), distinct from a picked-up orange entry. Status
  text stays in the bar above the icons, with contextual hints right-aligned
  when focused on an app. The header settings cog is muted unfocused and turns
  white on focus.
- The kit moves the cursor, bars, dialogs and notices by itself (SDK
  `docs/ui.md`, "Motion"): `UiRenderer::prepare()` puts `motion_key()` in the
  view so the session draws while something moves. Nothing in a view may
  depend on the clock otherwise.
- Pictures come from the SDK kit (`nbt/ui/art.hpp`, SDK `docs/ui.md`,
  "Pictures"), never from Manager's own assets: the install card shows the
  step under way and the success (`installArt()`, placed with
  `ui::draw::play()`: the kit plays it and draws only its part again), the
  page a phone while pairing, an open box for a list with nothing in it and
  the failure mark on an error (`pageArt()` in `ui_renderer.cpp`).
  Settings > Display > Animations (`motion`) stills all of it:
  `ThemeWatch` passes it to `ui::set_motion()`.
- `src/gui/install_view.cpp`, `install_card_helpers.cpp`, and `install_draw.cpp`
  keep icon, name and version visible through review, progress and result, in
  one accented card anchored at a fixed vertical baseline: head, a status block
  at its right (Install/Cancel, then the step's picture with the percentage and
  step, then the green OK button plus optional Open button on single-app
  installs), the notes, a draining countdown bar on auto-closing results, and
  the steps as one bar along the bottom (`ui::draw::live_bar()`, a rounded check
  mark at each step's end). The same panel from a phone upload's first byte to
  the result: while the package arrives the worker's `STATUS` names it from
  its manifest (`receiving_status.cpp`, not checked yet) and the panel shows
  the installed application's icon and name; a parcel and "Receiving a
  package" until that much is in. Install/Cancel are compact,
  wider-than-tall buttons at the top right, initially focused on Cancel.
  Preserve overall and current-stage progress, every permission warning in
  dense reviews, and Manager self-update restart handling. The card omits
  release-note prose.

## Checks and captures

Use the affected presentation, artwork, redraw and UI integration tests;
`tests/test_presentation.py`, `test_app_artwork.cpp` and `test_redraw.cpp` cover
the package/preview and renderer boundaries. `tools/simulator_fixtures.py`
seeds simulator artwork from the app repositories. Rendering changes also
follow the VM pixel-parity requirement in `AGENTS.md`; wording uses gui-text.

When a screen changes, refresh the real simulator captures and corresponding
website previews. Keep host/simulator checks distinct from a head-unit test.
