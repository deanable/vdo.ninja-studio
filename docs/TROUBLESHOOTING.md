# Troubleshooting and known issues

## Where the logs are

OBS writes its log to:

```text
%APPDATA%\obs-studio\logs\
```

On this machine that is `C:\Users\Dean\AppData\Roaming\obs-studio\logs`.
The newest file has the date and time in its name.

Search the log for:

- `vdoninja-studio` — plugin load and locale messages
- `VdoGuestSource:` — guest source type registration, create, update, destroy
- `VdoOutputSource:` — output feed URL changes
- `[RoomStateManager]` — guest joins, leaves and state changes
- `[VdoBridge]` — director page and remote API messages
- `[FeedbackDetector]` — Return Feed feedback guard

Password and API key values are masked as `***` in logged URLs.

## Common problems

### No video from a guest source

- Check the log line
  `VdoGuestSource: created guest source video=<id> audio=<id> URL=...`.
  The URL must contain `?view=<streamId>&room=<room>&solo...` and must not
  contain `:s`. In VDO.Ninja, `:s` means "screen share only" and stops camera
  video.
- The stream ID must be a current guest in the room. Old saved sources with a
  placeholder ID (for example `VdoGuestSource.Name`) are rejected.
- A source saved with no stream ID falls back to the first guest in the room.
- The private video browser loads only while the source is active in the
  current scene. If the source is in a hidden scene, it does not load.

### The output feed shows the director control room

The output feed must use a scene link, not a director link:

```text
<server>/?scene=0&room=<room>&cleanoutput...
```

The director link `?director=<room>` opens the control room and is only used
by the hidden bridge in `VdoBridge`.

If an old output source still shows the control room, remove it from the scene
and add **All Guests Feed** or **Room Output Feed** again.

### The guest source shows a mix of all guests

Check the source type in the Add Source menu. Use
`Guest Video Feed: <guest name>` for one guest.
**All Guests Feed** and **Room Output Feed** show the whole room on purpose.

### Audio feedback or echo

- All private browser pages use `reroute_audio = true`. Their audio goes into
  OBS only and never plays through the computer speakers.
- The guest video browser also has `&noaudio` in its URL and is muted with
  `obs_source_set_muted`. Only the guest audio browser feeds the parent source.
- Do not add the same guest audio twice (for example the guest source and the
  output feed in the same scene unmuted), and do not monitor through speakers
  in a room where guests can hear them.
- Turning **Audio Feed** to **None** skips the audio browser fully.

### The property lists show old or fake guests

The lists only show current room guests, cached guests and the source's own
preset guest. IDs starting with `VdoGuestSource.` are skipped. A stream ID
that is not a guest in the current room is dropped from the audio setting on
create and update.

### Names show raw keys such as `VdoGuestSource.Name`

This happened when OBS did not load the locale file. The plugin now falls back
to built-in English names in `guestText()` / `outputText()`.
Make sure the locale file is at:

```text
C:\Program Files\obs-studio\data\obs-plugins\vdoninja-studio\locale\en-US.ini
```

### A guest is missing from the Add Source menu

Guest source types are registered when the dock receives the guest join event.
- Check that the room is started in the dock and the guest shows in the guest
  list.
- Check the log for
  `VdoGuestSource: registered source type 'vdoninja_guest_...'`.
- The Add Source menu lists each registered type once. If a guest rejoins with
  the same label, the existing type is reused and points at the new stream.

### The remote API does not answer

`getDetails returned no state yet` or a `'<action>' request failed` message
means the hidden director page is not connected to the API yet, or the
computer cannot reach `https://api.vdo.ninja`.
Check network access and the room name. Polling repeats every 2500 ms.

### Incoming chat or guest tally does not work

The plugin runs the Director page in a loopback iframe wrapper (`127.0.0.1`).
Check the log for:

- `[VdoBridge] Director page runs in the loopback iframe bridge` — active.
- `[VdoBridge] Loopback iframe bridge not available; incoming chat and guest
  tally are off` — the page loads directly. The HTTP API still works, but
  incoming chat and tally do not.
- `[LocalBridgeServer] listening on 127.0.0.1:<port>` — server started.

Incoming chat and hand raises are best effort: the wrapper forwards chat and
hand iframe events, and the dock parses several event shapes. If a host sends a
different shape, the message is not shown. The chat log is not saved.
Tally needs OBS Studio Mode for the green preview state; without it the guest
is red when in the output or program scene, otherwise off.

### Guest audio controls are disabled

**Guest audio...** acts on OBS guest sources (the `Guest Video Feed` source in a
scene), not on VDO.Ninja. Add the guest feed to a scene first. A guest without
an OBS guest source keeps Volume, Local mute and Listen disabled.

**Listen** sets OBS monitoring to Monitor Only and is guarded to one guest at a
time: turning Listen on for guest B turns Monitor Only off on every other guest
source. The dialog is a snapshot from when it opened, so the other rows still
show Listen as on until you close and reopen it. Select an audio monitoring
device in OBS Settings > Audio first. Monitoring only changes OBS output, and
the guest is still heard in the show mix. If Return Feed is on while any guest
source is set to Monitor Only, **Check...** adds a warning because that is a
common local feedback path.

### Active speaker does not highlight the guest

Active speaker uses the audio of the OBS guest sources and the VDO.Ninja
highlight (`soloVideo` toggle). It needs guest sources in a scene, and it only
toggles when the polled `featured` state differs and not more than once per
3 seconds. It is best effort.

### Return Feed turns itself off

The feedback guard watched the OBS program mix (Track 1) and found a growing
narrow-band tone (howling). The banner names the tone frequency, and the log
has:

- `[FeedbackDetector] feedback detected at <Hz> Hz (peak <dB> dBFS, rise <dB> dB): Return Feed turned off`

Return Feed is turned off and held talkback is cancelled. Fix the loop (use
headphones, lower or mute the speakers) before you turn Return Feed on again.
The detector only runs while Return Feed is on. It is a best-effort guard:
sustained tones or music can trigger it. Tune it with the constants at the top
of `src/core/FeedbackDetector.cpp` (tone range, minimum level, rise, stable
frames, tonality and frequency tolerance).

### ISO recording does not start or files are missing

The **ISO** menu needs an OBS guest source for the guest: add its
`Guest Video Feed` source to a scene first. Check the log for:

- `[GuestRecorder] ISO recording started guest=<name> file=<path> (WxH)`
- `[GuestRecorder] ISO recording stopped guest=<name> file=<path>`
- `[GuestRecorder] ISO recording stop is slow guest=<name> file=<path>`: OBS
  did not stop the output 1 s after the stop request (forced stop) and 3 s
  after that. The dock stays responsive and keeps checking the output.

The banner shows the reason when start fails: no OBS guest source, OBS video or
audio not ready, no video size yet, no recording folder, `ffmpeg_output` not
available, or an `ffmpeg_output` start error. OBS ships `ffmpeg_output` in
`obs-ffmpeg` by default.

Files go to the OBS recording folder (`SimpleOutput/FilePath` in Simple mode,
`AdvOut/RecFilePath` in Advanced mode), with fallback `~/Videos`. The file name is
`iso_<guest name>_<date>-<time>.mkv`. Each recording uses libx264 at 4000 kbps
and AAC at 160 kbps, so CPU use grows with guest count. Stop returns at once;
the file closes after OBS stops the output (checked every 100 ms). If OBS has
not stopped the output after 1 s, the dock forces the stop without blocking the
dock. The `.mkv` stays readable after a forced stop or crash.

### A load error remains after uninstall

Run the uninstaller from Windows Settings or Apps. It deletes the DLL, the
JSON, the locale folder and legacy paths (see the installer script).
If an old build left files in `%ProgramData%\obs-studio\plugins\vdoninja-studio`,
the `InstallDelete` and `UninstallDelete` entries remove them.

## Known issues in the code

These are recorded as found while documenting. They were last reviewed against 1.0.32.

1. **`guestOnAirToggled` is unused.**
   The details table no longer has an On/Air button: scene membership is
   handled by the Guest tiles (Add/Remove) and the Add all / Remove all
   buttons, which call `sendSceneMembershipCommand` directly. The
   `guestOnAirToggled` signal and `DirectorDock::onGuestOnAirToggled` remain,
   but nothing emits the signal, so the connection in `plugin-main.cpp` is
   inactive. Scene membership still works through the paths above.

2. **The Slot button in the details table tracks server state.**
   The Slot column toggles between `No slot` and `Slot 1` through
   `sendSetSlotCommand`. Its label is updated from the polled `slot` value in
   `RoomStateManager`, so it reflects the room state rather than a local
   toggle.

3. **`refreshGuestTable()` is not called anywhere.**
   The table is updated row by row through `onGuestJoined`, `onGuestLeft` and
   the state callback.

4. **The generic `vdoninja_guest_source` type can still be chosen.**
   Saved scenes that contain the old generic type load it with the first room
   guest as a fallback when no stream ID is saved.

5. **Guest source types stay registered for the whole OBS session.**
   libobs has no unregister call, so a guest that left keeps its entry in the
   Add Source menu until OBS restarts. Its cache data is removed, so it
   disappears from the property lists.

6. **`WinHttpGet.hpp` is Windows only.**
   The file body is inside `#ifdef _WIN32`, and the plugin is built for
   Windows only.

7. **Tally to guests is best effort.**
   Since 1.0.27 the dock sends a per-guest `tallylight` iframe command
   (`onair`/`standby`/`off`) when the guest's output state or OBS program/preview
   scene membership changes. It needs the loopback iframe bridge. The old cached
   `VdoGuestSourceData.tally` update in `onSceneChanged` is still 1/0 only.
