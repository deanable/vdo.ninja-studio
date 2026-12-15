The design is sound. The code has real bugs. Four core paths fail at runtime:
1. The guest source does not show a viewer.
2. Bridge events never arrive.
3. The dock table does not fill.
4. Removal and unload leak or crash.

I read all source. I did not build it. I did not run OBS. I did not test against a live VDO.Ninja room.

What works

-  RoomStateManager : the locking is correct. Shared and unique locks are used right. Callbacks run after unlock. Load and save are safe.
- Layout: core / sources / ui split is clean. The bridge isolates the postMessage work in one place.
- Spec:  spec.md  is a good contract. §5.1–5.4 name the right concerns.

Critical defects

1. The solo/preview URL is wrong—the viewer will not work

 VdoGuestSource.cpp  builds the URL with  push=<streamId> .  push  is the publish parameter. For viewing you need  view=<streamId> .  label=  is only a display name. The URL has no  view  and no  solo  flag.

Also:  view ,  cleanoutput ,  bitrate ,  codec  are set as  browser_source  properties. They belong in the URL query. VDO.Ninja reads them from the query string.

Side issue: this URL logic is a copy of the logic in  VdoBridge . Use one builder.

2.  control_level = 0  blocks the events

 VdoBridge.cpp:137  sets  control_level = 0  with the comment  // NONE - no OBS API access from CEF .

But  INJECTED_JS  (lines 34–49) calls  window.obsstudio.emitEvent . With control level NONE, obs-browser does not expose  window.obsstudio . The call throws. No event ever reaches the bridge. The guest list, tally, mute state—all dead.

Set  control_level = OBS_BROWSER_CONTROL_LEVEL_ADVANCED  (3) or  READ_OBS  (2). Then  INJECTED_JS  can work.

3. The script runs before the iframe exists

 INJECTED_JS  is injected right after  obs_source_create_private . At that moment the CEF page is not loaded and  document.querySelector('iframe')  is  null . The null check stops it, and there is no retry.

Inject on  page-load  /  obs_browser_state_changed , or poll in the script until the iframe is ready.

 execute_js  at line 197 has the same timing problem. It only logs a warning when the proc handler is missing.

4. The dock table never fills

 DirectorDock.cpp  wires callbacks with queued  QMetaObject::invokeMethod(name, ...) . That fails because:
-  onGuestJoined ,  onGuestLeft ,  onGuestStateChangedCallback ,  onTallyChanged ,  onMicToggled ,  onBlindToggled ,  onGuestKicked ,  onBitrateChanged  are not slots.
-  Q_ARG(const std::string&, ...)  is not a registered metatype, so the queued call cannot marshal it.

Fix: declare them as slots and register the type, or—better—use a plain  QMetaObject::invokeMethod  with a lambda, or  QSignalBlocker -free direct signal/slot with  QString / QVariant  payloads.

5. Ownership leaks and crashes

In  VdoGuestSource.cpp :
-  createGuestSource  overwrites  guests[streamId]  and leaks the old  privateSource .
-  destroyGuestSource  only matches  privateSource == source . Callers pass the public source, so guests are never removed.
-  updateGuestData  writes  guests[data.streamId] = data  and can clobber  privateSource .
-  getPrivateSource  returns a raw pointer after the lock is released.
-  roomState_  is dereferenced with no null check and no lock.
- The singleton destructor runs after libobs unloads.

Use  obs_source_create_private , add  OBS_SOURCE_DO_NOT_DUPLICATE , key the map by  streamId  only, and take a strong reference ( obs_source_get_ref ) before you return.

6.  plugin-main.cpp 

- Missing  obs-browser  is only a  LOG_WARNING . Load the module anyway and the browser source is a null function pointer → crash. Return  MODULE_FAILURE .
-  obs_module_unload()  deletes the manager without releasing private sources.
-  vdoninja_guest_source_create  returns  nullptr .
-  vdoninja_guest_source_info  is  static  in the  .cpp  but declared  extern  in the header. Link error risk.
- Output flags say  OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW  while  video_tick  and  video_render  are null. Use  OBS_SOURCE_VIDEO  only, or implement the draws.
- Three owners of the manager (singleton, extern global,  g_guest_source )—double-free risk.
- Tally subscription is a TODO.

Medium

-  buildDirectorUrl  puts  ?password=  unencoded. The mask logic ( find("password=")  /  find('&') ) breaks when the password is the last parameter. Use  QUrlQuery .
-  command.dump()  is injected raw into JS. A quote in a value breaks the script, or injects code. Use  nlohmann::json::dump()  properly escaped, or a JSON-encoded payload.
- postMessage origin is hard-coded  'https://vdo.ninja' . A custom host fails. Pass the host through.
- Undocumented actions: the plugin sends  "guestList"  and  {"getGuestList":true} . The VDO.Ninja API reference lists  mic ,  camera ,  hangup ,  bitrate ,  getGuestList ,  muteScene ,  volume . The  "guestList"  action string is not documented; the object form is. Confirm against the live API.
- Dead branch:  action == "guestList"  calls  is_array()  on an object. Unreachable.  guest-left  duplicates the  streamId / uuid  lookup.
-  removeGuestRow  matches table rows by label text, not  streamId . Duplicate labels remove the wrong row.
-  addGuestRow  lambdas capture  &data  by reference (dangling) and  row  by value (stale after  removeRow ). Tally/mute/blind/bitrate/kick handlers are TODO stubs.
-  refreshGuestTable  clears  guests  and does not repopulate.
-  onCopyInvite ,  onOpenSettings  are empty.  onTerminateRoom  just calls  onDisconnect .
-  guests  vector and  guestTable  rows can desync.

Build / packaging

-  CMakeLists.txt  links  OBS::libobs ,  OBS::obs-frontend-api , Qt6—no obs-browser. You use  obs_source_create_private("browser_source")  and  proc_handler_call , so link it.
-  NLOHMANN_JSON_INCLUDE_DIR  hard-codes  .deps/obs-deps-2025-07-11-x64/include . Use the obs-deps variable.
- C++20 is set twice.
- Version mismatch:  buildspec.json  = 1.0.6,  data/vdoninja-studio.json  = 1.0.0.
-  src/plugin-main.cpp.bak  should not ship.
-  spec.md  lists a  GuestControlWidget  that does not exist. Fix the broken Markdown escapes.

Order of work

1.  control_level  + iframe-ready injection. Without this, nothing else matters.
2. Fix the preview URL ( view= , query params).
3. Fix dock slot/metatype wiring.
4. Fix source ownership ( obs_source_create_private , key by  streamId ,  get_ref ).
5. Fail module load when obs-browser is absent.
6. Link obs-browser, fix the include path, fix versions.

Not checked

- No build. No OBS run. No live VDO.Ninja room.
- Dock calls at  plugin-main.cpp:99  and  :214  are not confirmed against OBS 31.1.1 headers.
- The  guestList  action name is not confirmed against the live API.