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

### A load error remains after uninstall

Run the uninstaller from Windows Settings or Apps. It deletes the DLL, the
JSON, the locale folder and legacy paths (see the installer script).
If an old build left files in `%ProgramData%\obs-studio\plugins\vdoninja-studio`,
the `InstallDelete` and `UninstallDelete` entries remove them.

## Known issues in the code

These are recorded as found while documenting. They were last reviewed against 1.0.20.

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

7. **The hidden director page does not add tally state.**
   Tally shown in the dock is `Green` when a guest source is shown in the
   current scene (`onSceneChanged` sets it to 1), `Off` otherwise, and `Red`
   only when the room state reports `isInProgram`. The remote API has no
   tally command, so `sendSceneStateCommand` only logs.
