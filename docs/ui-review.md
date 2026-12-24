# VDO.Ninja Director dock — UI review & implementation handoff

**Status:** design review complete · no C++ changed
**Scope reviewed:** `src/ui/DirectorDock.*`, `src/ui/GuestWall.*`, `src/ui/DirectorDockShows.cpp`, `src/ui/DirectorDockFeedback.cpp`, `src/ui/DirectorPreview.*`, dock registration in `src/plugin-main.cpp`
**Companion artifacts:** `docs/ui-review/wireframe.html` (layout reference), `docs/ui-review/icons/` (icon set), `docs/ui-review/icons.html` (contact sheet)

This document is for the implementation developer. It inventories the current controls, explains why the panel feels like a pile of buttons, proposes a three-zone structure, and lists the changes in priority order. Line references point at the current source so each item is easy to locate.

---

## 1. What the panel is today

The dock has two top-level states: a **login panel** and, after connecting, a **full UI** containing a room bar, a bitrate bar, a guest page, and a room-management page. Guest actions are spread across a wall of hover chips, a `Guests` menu, a hidden details table, and a guest-audio dialog.

### Control inventory by surface

| Surface | Controls | Source |
|---|---|---|
| Login | Server combo, optional custom URL, `Connect to vdo.ninja` | `DirectorDock.cpp:821` |
| Room bar | Room name, `Password protected` + password, `Start Room`, `Disconnect`, `Copy Invite` (split, 4 menu items), `Settings`, `Room Management`, `Output scene:` spin 1–8, `Auto-add to output`, `Return Feed` | `:894` |
| Bitrate bar | Label, spin 0–20000 kbps (`No limit`), `Apply` | `:999` |
| Guest page top | View combo (Guest tiles / Director page), `Live video`, `Guests ▾`, `Show ▾`, `More ▾`, guest count, alert label | `:174` |
| Guest page actions | `Talkback (hold)`, chat input, `Send`, `Quick ▾`, banner label | `:248`, `:353` |
| Layout bar | `Layout:` + 9 thumbnails (Auto + 1–8) in a fixed 74 px scroller | `:735` |
| Guests menu | Add selected, Remove selected, Mute selected, Add all, Remove all, Mute all ✓, Active speaker ✓ | `:405` |
| Show menu | Save show…, Load show ▸, Save preset…, Load preset ▸, Auto layout ✓, Undo remove | `:440` |
| More menu | Details table ✓, Hide Director page ✓, Guest audio…, Check…, ISO ▸ | `:502` |
| Quick menu | To selected guest ✓, You are live, Please mute, 30 seconds, Wrap up | `:365` |
| Per-tile hover toolbar | 9 chips in 2 rows: Mute, Blind, Add/Remove, Hide, Kick / Highlight, Copy ID, Copy link, Rename | `GuestWall.cpp:645` |
| Details table (hidden) | 9 columns, per-row `Mute`, `Blind`, `Slot`, `Kick` | `:1037`, `:1484`, `:1496`, `:1508`, `:1535` |
| Room management | Room/Status/Action table, `Create Room`, `Back to Guests`, per-row `Terminate` | `:1055`, `:1103` |
| Guest audio dialog | Per guest: volume slider, local mute, `Listen`; `Close` | `:2000` |

Roughly 60+ interactive controls across eight surfaces, with heavy overlap.

---

## 2. Why it reads as a "hot mess"

1. **The same action exists on three to five surfaces.** Mute is a tile chip, a `Guests` menu item, a hidden button (`:251`), a details-table button (`:1484`), and a local-mute checkbox in the audio dialog. Add/remove is a tile chip, two menu items, "Add/Remove all", `Auto-add`, and the scene spin. Kick is a tile chip and a table button.
2. **Three competing guest models.** Hover chips on tiles, selection + menu actions, and a hidden table with its own buttons. Selection only works through the hidden table (`selectedGuestIds`, `:1865`), so selection-based actions are invisible in the main tile view.
3. **No visual hierarchy.** Nearly everything is a default `QPushButton`/`QToolButton`: `Start Room`, `Disconnect`, `Settings`, `Room Management`, `Copy Invite`, and destructive `Return Feed` carry equal weight (`:918`–`:955`). Only login `Connect` is styled primary.
4. **Modes are styled as one-shot buttons.** `Return Feed`, `Talkback`, `Auto layout`, `Live video`, and bitrate apply are persistent modes mixed into rows of actions.
5. **The nine-thumbnail layout strip dominates the panel** (`:735`): fixed 88×53 thumbs in a 74 px horizontal scroller for an occasional setting.
6. **Duplicated or broken affordances.** `Settings` only edits the server URL already chosen at login (`:1308`); `Create Room` merely focuses the name field (`:1368`); `Room Management` and `Back to Guests` duplicate each other (`:1326`); the `Output scene:` label is separated from its spinbox by two checkboxes because the spin is added last (`:958` vs `:990`).
7. **Destructive actions sit beside safe ones.** `Kick` is the fifth chip in the bottom tile row, next to `Hide` and `Add`.

---

## 3. Target structure

Three zones; each action appears once, plus its overflow entry.

```text
┌ ROOM ────────────────────────────────────────────────── ⋯ ┐
│ [room name] [■ Stop] ● Live                                │
│ OUTPUT  scene [1] · [6000] kbps · [x] Auto-add             │
│ SHARE   [Invite ▾]    FEED  [Return feed] [Talkback (hold)]│
├ 2 selected ─ guests ───────────────────────────────────────┤
│ [Mic] [On air] [⋯]                      Layout [Auto ▾]    │
├────────────────────────────────────────────────────────────┤
│  guest tiles: state badges + hover [Mic] [On air] [⋯]      │
├ DETAILS (read-only) ───────────────────────────────────────┤
│ Name · Tally · Slot · Bitrate · Resolution · Health         │
└────────────────────────────────────────────────────────────┘
```

**Rules**

- One primary action per zone. In the room bar the primary is start/stop; everything else is secondary or ghost.
- `Return Feed` and other consequential toggles get a distinct treatment, not the same weight as `Auto-add`.
- Per-tile controls are limited to three (Mute/Unmute, On air/Off air, overflow). `Kick`, `Blind`, `Hide`, `Highlight`, `Copy ID`, `Copy link`, and `Rename` live in the overflow.
- The details table is telemetry only. No buttons, no second control surface.
- Low-frequency items (`Settings`, `Room management`, `ISO`, `Preflight`, `Details`, `Hide Director page`) collapse into one `⋯` menu.

---

## 4. Implementation plan (priority order)

### P0 — remove duplicated control surfaces

1. **Make every action a single `QAction`.** Define each action once (text, icon, shortcut, checkable state, enabled state) and reuse it in the toolbar, overflow menu, tile overlay, and shortcuts. Delete the hidden-button pattern (`addSel`, `remSel`, `muteSel`, `muteAll`, `undoButton_` at `:251`–`:264`) that menus currently click through `addTrigger` (`:407`).
2. **Add one shared selection model.** A `GuestSelection` (a `std::set<std::string>` of stream IDs plus change signal) or a `QItemSelectionModel` over the guest table. Tiles set and read the same selection; the context bar renders from it. `selectedGuestIds()` (`:1865`) then works without the table being visible.
3. **Reduce the tile overlay to three controls.** Keep Mute/Unmute, On air/Off air, and `⋯`. Move `Blind`, `Hide`, `Highlight`, `Copy ID`, `Copy link`, `Rename`, and `Kick` into the `⋯` menu (`GuestWall.cpp:656`–`:665`). This alone removes ~6 hit targets per tile.
4. **Make the details table read-only.** Strip the `Mute`/`Blind`/`Slot`/`Kick` cell widgets (`:1484`–`:1552`). Keep Name, Tally, Slot, Bitrate, Resolution, Health. If the table is not needed, delete it and use the tile badges instead.

### P1 — group, rank, and shrink

5. **Zone the room bar** into Room / Output / Share / Feed groups with `QGroupBox` or a labeled `QFrame` row; add the trailing `⋯`. Give the primary start/stop button the accent style and keep all others neutral.
6. **Fold low-frequency controls into one overflow menu:** `Settings…`, `Room management`, `ISO ▸`, `Preflight check`, `Details table ✓`, `Hide Director page ✓`. Remove the standalone `Settings` and `Room Management` buttons from the room bar (`:949`–`:955`).
7. **Move the layout picker into a popover.** Replace the 9-thumb, fixed-height scroller (`:735`–`:792`) with a `Layout ▾` button that opens a 3×3 grid of the same previews. Keep `Auto` as the first item and preserve `applyLayoutForCount` (`:1877`).
8. **Fix the room-bar ordering bug:** add `sceneSelectorSpin` next to its label rather than after the checkboxes (`:990`).
9. **Merge `Settings` into the connection surface.** It currently duplicates the login server selector; move server URL editing into the login/server area and drop the room-bar dialog (`:1308`).
10. **Delete the dead `Create Room` button** or make it actually create a room. Today `onCreateRoom` only focuses the name field (`:1368`). `Back to Guests` duplicates the toggle (`:1326`); keep one.

### P2 — vocabulary, states, and keyboard

11. **One state vocabulary.** Use `On air` / `Off air` everywhere (tile badge, table tally, menu) instead of mixing `Add` / `Remove`, `IN OUTPUT`, and `onAir`. Use `Muted` consistently; label the OBS-local concept as `Mute in OBS` and the VDO concept as `Mute on VDO`.
12. **Distinct destructive styling.** `Kick`, `Stop room`, and `Terminate` get a danger treatment and a confirmation; never place them beside safe chips.
13. **Disable instead of hide.** Keep controls in place and disabled when the room is not running; this stabilizes layout and teaches locations.
14. **Preserve shortcuts:** `Ctrl+Shift+A` add, `Ctrl+Shift+R` remove, `Ctrl+Shift+M` mute, `Ctrl+Z` undo (`:584`–`:598`). Show them in the overflow menu text.
15. **Consistent feedback.** Route the 10-second undo (`:561`–`:604`), reconnects, and "Poor connection" notices through one banner/toast area instead of ad-hoc labels (`:528`, `:1630`).

---

## 5. Icon set

25 line icons, 24×24 viewBox, 1.75 stroke, round caps/joins, drawn as `currentColor`. Files live in `docs/ui-review/icons/`; the contact sheet is `docs/ui-review/icons.html`.

| Action | Icon(s) | Notes |
|---|---|---|
| Mute / unmute | `mic` | — |
| Muted | `mic-off` | Toggle pair with `mic` |
| On air | `on-air` | Red when active |
| Off air | `off-air` | Toggle pair with `on-air` |
| Blind | `camera-off` | — |
| Hide from room | `eye-off` | — |
| Highlight / solo | `star` | — |
| Copy stream ID | `hash` | — |
| Copy solo link | `link` | — |
| Rename | `pencil` | — |
| Kick | `user-minus` | Danger colour |
| Invite | `user-plus` | — |
| Start room | `play` | — |
| Stop / disconnect | `stop` | — |
| Return feed | `headphones` | Toggle |
| Talkback (hold) | `talkback` | Momentary |
| Layout | `grid` | Pairs with layout popover |
| Settings | `gear` | Overflow |
| Overflow | `ellipsis` | — |
| Bitrate | `gauge` | Room bar |
| Output scene | `layers` | Room bar |
| Send chat | `send` | — |
| Undo remove | `undo` | — |
| Preflight | `check-circle` | Overflow |
| ISO recording | `record` | Overflow |

**Sizing:** 16 px in the room bar and tile overlay, 20 px in the context toolbar, 24 px in menus, 32 px only for touch. Keep the stroke at 1.75 to stay legible at 16 px.

**Qt integration**

1. Move/copy the SVGs into `src/ui/icons/` (or `data/icons/`) and add a Qt resource file:

```xml
<RCC>
  <qresource prefix="/vdoninja">
    <file>icons/mic.svg</file>
    <file>icons/mic-off.svg</file>
    <!-- … -->
  </qresource>
</RCC>
```

2. `AUTORCC` is already on (`CMakeLists.txt:98`), so adding `resources.qrc` to the `vdoninja-studio` target is enough. Load with `QIcon(":/vdoninja/icons/mic.svg")`.
3. **`currentColor` caveat:** Qt's SVG renderer does not resolve `currentColor`; it renders black. Either bake a concrete stroke colour per theme (`#e8ebf0` on dark) or recolour the pixmap at load. The web wireframe uses `currentColor` intentionally.
4. Use `QAction::setIcon`, keep a text label beside the icon for primary controls, and give icon-only buttons an `accessibleName` + tooltip.
5. Switch icons with state: `mic` ↔ `mic-off`, `on-air` ↔ `off-air`, `play` ↔ `stop`.

---

## 6. Wireframe notes

`docs/ui-review/wireframe.html` is a self-contained structural reference, not production Qt.

- Click a tile to select it; the context bar count and buttons update.
- Tile hover/focus reveals the three-action overlay (Mute/Unmute, On air/Off air, `⋯`).
- `Invite`, `⋯`, and `Layout` open real menus; the layout grid updates the label.
- `Return feed` toggles; `Talkback` is momentary (press and hold).
- `Details` toggles from the `⋯` menu; the table is read-only.
- `Guest audio…` opens a native dialog.
- The dark palette and compact density mirror the OBS environment. Body type is 13–14 px to match dock density, a deliberate departure from the 16 px web baseline.

---

## 7. Acceptance checklist

- [ ] Each action has exactly one `QAction` and one primary surface, plus at most one overflow entry.
- [ ] Tiles and table share one selection model; the context bar works with the table hidden.
- [ ] Tile overlay has three controls; destructive `Kick` is only in overflow.
- [ ] Details table has no action widgets.
- [ ] One primary button per zone; `Return Feed` is visually distinct.
- [ ] Layout picker is a popover; the 74 px scroller is gone.
- [ ] Room-bar label/control ordering is correct (`Output scene` next to its spin).
- [ ] `Settings` no longer duplicates the login server selector; `Create Room` is real or removed.
- [ ] Labels use one vocabulary (`On air` / `Off air`, `Muted`).
- [ ] Icons render at 16 px with correct state swaps and accessible names.
- [ ] Existing shortcuts still work and are listed in the overflow.
- [ ] Disabled states replace hidden states where the room is not running.

---

## 8. Assumptions and open questions

- **Assumed:** the dock continues OBS's dark theme and compact density; no new brand language is introduced.
- **Assumed:** `Details` remains available as read-only telemetry. If nobody uses it, delete it rather than maintaining two views.
- **Open:** should chat move to its own tab instead of sharing the action row? Current chat input + `Send` + `Quick` competes with guest actions.
- **Open:** should `Room management` become a dialog instead of a stacked page, so the room bar stays single-purpose?
- **Open:** what is the minimum dock width the team wants to support? The current room bar assumes a wide dock; below ~600 px it should wrap into stacked groups (the wireframe already does).

---

## Appendix — current label → proposed label

| Current | Proposed |
|---|---|
| `Add` / `Remove` (tile) | `On air` / `Off air` |
| `IN OUTPUT` badge | `On air` |
| `Mute` / `Unmute` (tile, table, menu) | `Mute` / `Unmute`, with `Mute on VDO` in menus |
| `Blind` / `Unblind` | `Camera off` / `Camera on` |
| `Hide` / `Unhide` | `Hide from room` / `Show in room` |
| `Kick` | `Kick from room` |
| `Copy Invite` | `Invite` (split) |
| `Check...` | `Preflight check` |
| `Auto-add to output` | `Auto-add new guests` |
