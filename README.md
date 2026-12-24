# VDO.Ninja Studio

VDO.Ninja Studio is a native C++ plugin for OBS Studio on Windows.
It puts VDO.Ninja guest video and audio directly into OBS scenes.
You do not need a separate browser window.

The plugin adds:

- A **VDO.Ninja Director** dock inside OBS.
  You use it to pick the server, enter the room name, start the room, see guests,
  copy invite links and control guests.
- **One OBS source type for each guest in the room.**
  Each guest type shows video, audio and a name.
- **All Guests Feed**. It shows every guest in the room as one mixed video.
- **Room Output Feed**. It shows the same room mix. It has its own room,
  password, codec and bitrate settings.

Current version: **1.0.34** (see `vdoninja-studio-installer.iss`,
`data/vdoninja-studio.json`, `buildspec.json`).

### Auto-add guests to output

The room bar includes an **Auto-add to output** checkbox. When it is on,
every guest that joins the room is added to the output scene automatically.
The scene number is the one in the **Output scene** selector (1-8).

This saves you from clicking **On air** for each guest.

### Return Feed (OBS Program to Guests)

The room bar also includes a **Return Feed** checkbox. When it is on, the OBS
program audio is sent to all guests in the room. This is useful when the director
is also a performer and wants to share the finished scene with remote guests.

When Return Feed is enabled, the Director URL gets the `&noaudio` parameter, which
prevents the director page from capturing local microphone audio. This eliminates
the audio feedback loop. Use headphones for everyone who speaks to prevent echo.

The Return Feed setting persists across OBS restarts.

### Director show bar (1.0.22)

A new **show bar** sits above the guest wall.

The room bar has four named zones: **Room** (room name, password, Start Room /
Stop Room), **Output** (scene, bitrate, Auto-add new guests), **Share** (**Invite**
link menu) and **Feed** (**Return feed**, **Talkback**). One overflow button
(ellipsis icon, "More options") at the end opens the overflow menu: **Settings...**, **Room management**, **ISO
recording**, **Preflight check**, **Details table**, **Hide Director page** and
**Guest audio...**.

The view row has the view selector, **Live video**, **Layout: <name>** and
two menus: **Guests** and **Show**. The Layout button opens a 3 x 3 grid of
layout previews. The second row has the chat box, **Send** and **Quick**.

- **Guests** — Put selected on air, Take selected off air, Mute selected on VDO, Put all on air, Take all off air, Mute all on VDO, Active speaker.
- **Show** — Save/Load show, Save/Load preset, Auto layout, Undo.

- **Show rundown** — Save guest order, slots, output state, mute and layout under a
  name. Load it later with one click. Guests match by name, because stream IDs
  change on reconnect.
- **Safe presets** — Save scene, layout and slots only. Load a safe set with one click.
- **Auto layout** — Pick layout by guest count: 1 guest = layout 1, 2 = 5, 3-4 = 7,
  5 or more = 8. Runs on join and leave.
- **Talkback (hold)** — Hold the button to send program audio to all guests.
  Release restores the prior Return Feed state. The API has no per-guest talkback.
- **One selection** — Click a tile to select a guest. Ctrl+click adds or removes a
  tile. The details table uses the same selection, so you can select in either
  place. Then use **Guests ▸ Put selected on air**, **Take selected off air**, or
  **Mute selected on VDO**. **Take all off air** asks for confirm.
- **Tile controls** — Each tile has three controls: **Mute/Unmute**,
  **On air/Off air**, and **More**. **More** opens Camera off/Camera on, Hide
  from room/Show in room, Highlight, Copy stream ID, Copy solo link, Rename…
  and **Kick from room** (red, asks first). The tile body selects the guest;
  drag a tile onto another tile to swap slots.
- **Undo** — Put the last guest taken off air back on air for 10 seconds.
  Kick asks for confirm first.
- **Hotkeys** — Ctrl+Shift+A put selected on air, Ctrl+Shift+R take selected off
  air, Ctrl+Shift+M mute selected on VDO, Ctrl+Z undo. The menus show them.
- **Stop and Terminate ask first** — **Stop Room** (red while the room runs)
  and **Terminate** (red) ask for confirmation. Controls that need a running
  room are grey (disabled), not hidden.
- **One notice area** — Undo, reconnect, auto-add and Poor connection notices
  show in one banner above the guest wall.
- **Health column** — The details table is read-only. It shows Name, Tally, Slot,
  Bitrate, Resolution and Health (Good, Fair, or Poor from bitrate and packet
  loss). The API sends no signal value. Tiles already turn red on high packet
  loss.
- **Safe leave** — When a guest leaves or you kick a guest, the dock takes the guest
  out of the output first. The banner names the guest. A guest who returns within
  60 seconds shows as reconnected.

Limits: the VDO.Ninja API has no per-guest volume and no per-guest talkback.
Per-guest sound is therefore mute only, plus Mute all. Talkback goes to all guests.

### More dock tools (1.0.23)

- **Hide Director page** — A checkable item in the overflow menu hides the Director page picture.
  It is on by default. All controls still work while the page is hidden.
- **Chat send** — A chat box in the show bar. Enter or Send sends to all guests.
  **To selected guest** sends a director chat overlay to the first selected row.
  **Quick** sends a ready-made message in one click ("You are live", "Please mute",
  "30 seconds", "Wrap up"). Room, scene and toggles are saved in OBS settings;
  there is no settings file.

### Live show tools (1.0.27)

- **Incoming chat and hand raises** — The Director page runs in a small local
  wrapper page (loopback only). The wrapper listens to the VDO.Ninja iframe
  events and shows incoming chat messages and hand raises in the chat log under
  the show bar. Sent messages also appear there. This is best effort and needs
  the loopback bridge; if it cannot start, the page runs directly and only
  sending works. The log is not saved.
- **Guest audio (OBS sources)** — The **Guest audio...** button opens a window to
  set OBS volume (0-100%), local mute, and **Listen** for one guest at a time.
  These change the OBS guest sources only, not the guest's microphone. **Listen**
  sets OBS monitoring to Monitor Only for that guest and turns it off for the
  other guests; pick a monitoring device in OBS Settings first. Guests need a
  guest source in a scene before these controls work.
- **Active speaker** — Highlights the guest who speaks loudest, using the audio
  of the OBS guest sources and the VDO.Ninja highlight (`soloVideo`). Best
  effort: it needs guest sources in a scene, and it only toggles the highlight
  when the room state agrees.
- **Preflight check** — Lists problems before you go live: room not
  running, guests muted or blinded, guests not in the output, guests with a Poor
  connection, room without a password, Return Feed on, Return Feed on while an
  OBS guest source is set to Listen (OBS Monitor Only), and OBS not streaming
  or recording. During the show the dock shows the names of guests with a Poor
  connection and puts one line in the banner when a connection turns Poor.
- **Guest tally** — The dock sends a tally light to each guest through the
  Director iframe: red when the guest is in the output scene or their OBS source
  is in the program scene, green when their source is in the OBS preview scene,
  off otherwise. It needs the loopback iframe bridge and OBS Studio Mode for the
  green preview tally.

### Per-guest ISO recording (1.0.28)

- **ISO** — A menu in the show bar records each guest to its own local `.mkv`
  file. Pick **Record ISO: <name>** to start one guest, or
  **Stop all ISO recordings** to finalize every file. A guest needs an OBS guest
  source (its `Guest Video Feed` source in a scene).
- Each recording uses that guest source's video and audio. It does not use the
  OBS main mix or the OBS recording encoders. Files are written to the OBS
  recording folder as `iso_<name>_<date>-<time>.mkv` (OBS Simple Output folder,
  or Advanced Output recording folder).
- Video is H.264 (`libx264`, `preset=veryfast`, 4000 kbps) and audio is AAC
  160 kbps, through the OBS `ffmpeg_output` type. Each recording adds its own
  encoder, so CPU load grows with the number of guests.
- A recording stops when the guest leaves, on Disconnect, on Terminate and on
  plugin unload. Close OBS with the room still open only after stopping the
  recordings if you need clean finalization. `.mkv` files remain readable after
  a crash.
- This uses a private OBS view and audio stream per guest, the same approach as
  the Source Record plugin's Custom ffmpeg output. It needs `obs-ffmpeg`'s
  `ffmpeg_output`, which OBS ships by default.

### Return Feed feedback guard (1.0.31)

- While Return Feed is on (or talkback is held) and the room is running, the
  dock watches the OBS program mix for a growing narrow-band tone (howling).
- When it finds one, it turns Return Feed off, cancels a held talkback, and
  shows a banner: `Feedback detected (<Hz> Hz): Return Feed turned off`.
- Each trigger writes a log line with the tone frequency, peak level and rise.
- The detector listens to OBS program mix Track 1, 200-5000 Hz. It needs a tone
  that holds its frequency for about 0.25 s, grows by at least 6 dB and reaches
  -24 dBFS. It can be tuned in the constants at the top of
  `src/core/FeedbackDetector.cpp`.
- It is a best-effort guard: sustained tones or music can trigger it, and it
  cannot name the guest or device that caused the loop.

### Slot column in Director dock guest table

The director dock guest table now includes a **Slot** column (column 5, where the
former **On/Air** button was). Clicking it toggles a guest between **No slot** and
**Slot 1** (layout position). This uses the VDO.Ninja `setslot` API command instead
of the `addScene` command. The scene selector (**Output scene: 1-8**) at the top of
the dock still controls which program scene guests are added to, but the Slot column
specifies the layout slot within that scene.

| Slot button | Toggles guest between No slot and Slot 1 |
| --- | --- |

This is useful for positioning guests in the mixer layout without removing them
from the output scene.

## Requirements

- Windows x64.
- OBS Studio with the `obs-browser` module.
  OBS ships `obs-browser` by default. The plugin refuses to load without it.
- Visual Studio 2022 with the C++ desktop workload.
- CMake 3.22 or newer.
- Inno Setup 7 (only to make the installer).

The build downloads OBS 31.1.1 headers and prebuilt dependencies itself.
The OBS frontend test was done on OBS 33.0.3.

## Build

From a Git Bash shell in the project folder:

```bash
cmake --preset windows-msvc
cmake --build --preset windows-msvc-release
```

Output files:

- `build/RelWithDebInfo/vdoninja-studio.dll`
- `build/rundir/RelWithDebInfo/vdoninja-studio/` (JSON metadata and locale files)

The CMake preset downloads dependencies into `.deps/` on the first run.
`cmake/common/buildspec_common.cmake` builds `obs-frontend-api` from the OBS
source tree.

## Package the installer

```bash
"/c/Program Files/Inno Setup 7/ISCC.exe" vdoninja-studio-installer.iss
```

Output file: `Output/vdoninja-studio-setup.exe`.

The installer copies:

| File | Destination |
| --- | --- |
| `vdoninja-studio.dll` | `%ProgramFiles%\obs-studio\obs-plugins\64bit` |
| `vdoninja-studio.json` | `%ProgramFiles%\obs-studio\obs-plugins\64bit\vdoninja-studio` |
| `en-US.ini` | `%ProgramFiles%\obs-studio\data\obs-plugins\vdoninja-studio\locale` |

It also deletes files left by older installs.
The uninstaller removes the DLL, the JSON, the locale and the legacy
`%ProgramData%\obs-studio\plugins\vdoninja-studio` folder.

When you bump the version, change these three files together:

1. `vdoninja-studio-installer.iss` (`AppVersion=`)
2. `data/vdoninja-studio.json` (`"version"`)
3. `buildspec.json` (`"version"`)

## Use

1. Open OBS. Find the **VDO.Ninja Director** dock.
2. Pick the server. Use `vdo.ninja (default)` or `Self-hosted...` with a URL.
3. Click **Connect to vdo.ninja**.
4. Type the room name. Turn on **Password protected** if the room has a
   password. Click **Start Room**.
5. Copy an invite link with **Invite** and send it to a guest.
   The arrow next to the button has other link types:
   guest invite, guest invite with a name, guest invite with a stream ID,
   and a co-director link.
6. When guests join, they show in the guest list.
   Each guest also gets its own entry in the OBS **Add Source** menu, named
   `Guest Video Feed: <guest name>`.
7. To show the whole room as one picture, add **All Guests Feed** or
   **Room Output Feed** as an OBS source.

### Guest tiles

The **Guest tiles** view shows one live tile for each guest.
Each tile has a slot badge and a control bar that shows when the mouse is
over the tile:

| Control | What it does |
| --- | --- |
| Slot badge | Click to pick a layout slot (1-10) or **No slot**. The color matches the VDO.Ninja mixer. |
| Mute / Unmute | Mute or unmute the guest microphone. |
| On air / Off air | Put the guest in the output scene, or take the guest out. |
| More | Opens the **More** menu: Camera off/on, Hide from room/Show in room, Highlight, Copy stream ID, Copy solo link, Rename… and **Kick from room**. |

Drag one tile onto another tile to swap their slots.

Below the tiles, the **Layout** row shows small previews of the automatic
layout and the eight mixer layouts. Click one to change the layout that the
scene (output) viewers use.

### Guest source properties

Each guest source type opens the same properties:

| Setting | What it does |
| --- | --- |
| Name | Label used in the VDO.Ninja view link. It starts with the guest label. |
| Video Feed | Guest stream used for video. |
| Audio Feed | Guest stream used for audio, or **None**. |
| Codec | `h264`, `vp8`, `vp9` or `av1`. First choice is `h264`. |
| Bitrate (kbps) | Video bitrate from 500 to 20000, step 250. First choice is 4000. |

### Output feed properties

**Room Output Feed** and **All Guests Feed** have:

| Setting | What it does |
| --- | --- |
| Room | Room name. Empty means "use the room in the dock". |
| Password | Room password. Empty means "use the password in the dock". |
| Codec | `h264`, `vp8`, `vp9` or `av1`. |
| Bitrate (kbps) | Video bitrate from 500 to 20000, step 250. |

The output feed uses a VDO.Ninja **scene** link (`?scene=0&room=<room>`).
That link adds every guest in the room automatically and shows their mixed
video. It does not show the director control room.

## Project layout

```text
CMakeLists.txt                 Plugin target, dependencies, source list
CMakePresets.json              windows-msvc and windows-msvc-release presets
buildspec.json                 OBS and dependency versions and hashes
vdoninja-studio-installer.iss  Inno Setup script
data/
  vdoninja-studio.json         Plugin metadata
  locale/en-US.ini             English strings (flat key="value" lines)
src/
  plugin-main.cpp              OBS module load and unload
  core/
    RoomStateManager.hpp/.cpp  Thread-safe guest and room state, persistence
    VdoBridge.hpp/.cpp         Director page browser, remote API polling and commands
    VdoUrlBuilder.hpp          URL builders and helpers
    WinHttpGet.hpp             WinHTTP GET client
  sources/
    VdoGuestSource.hpp/.cpp    Guest source manager, per-guest source types
    VdoOutputSource.hpp/.cpp   Room Output Feed and All Guests Feed types
  ui/
    DirectorDock.hpp/.cpp      Qt6 dock widget (login, room bar, guest table)
    DirectorDockShows.cpp      Show and preset save/load (rundown and preset combos)
    DirectorDockFeedback.cpp   Return Feed feedback guard and preflight checks
cmake/                         OBS plugin template build helpers
docs/                          Documentation (see below)
.planning/                     Work notes and phase plans
spec.md                        Original technical specification
Improve.md                     Code review notes
```

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — how the parts fit together,
  data flow, threads, links, saved settings and the build pipeline.
- [docs/CODEBASE.md](docs/CODEBASE.md) — file-by-file and function-by-function
  reference of every source file.
- [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) — log lines, common
  problems and known code issues.
- [docs/Vdo - API reference - Ninja Docs.md](docs/Vdo%20-%20API%20reference%20-%20Ninja%20Docs.md)
  — the VDO.Ninja remote API reference.

## License

GPL-2.0-or-later. Copyright (C) 2025 Wednesday Solutions.
