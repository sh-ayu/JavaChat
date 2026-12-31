# JavaChat for Android: porting notes

## Decisions (2026-12-16)

- Target: Minecraft Bedrock **1.26.71.1** (arm64-v8a) on LeviLauncher Android. This matches the
  Android mod scene (BedrockTools, Uranium Client, LHolo) and lets us reuse known signatures.
- Loader: **preloader-android** (`LiteLDev/preloader-android`), packaged as a `.mcmod`
  (`"type": "preload-native"`). LeviLamina has no Android release, and the Android variants of
  LHolo, Arke and Sodium+ do not depend on it.
- Hooks: ARM64 byte signatures plus manual offsets. BedrockTools (MIT,
  `QYCottage/BedrockTools`) already has the ones phase 1 needs; credit it when they are reused:
  `MinecraftUIRenderContextFinish`, `MinecraftUIRenderContextDrawDebugText`,
  `MinecraftUIRenderContextFillRectangle`, `GuiDataAddMessage`, `ChatScreenOpen`,
  `ChatScreenDtor`, and the `GuiData` / `GuiMessage` offsets.
- Shared code: `src/core` (formatter, history, command suggestions, config) builds unchanged
  with NDK r28c, except that libc++ has no floating-point `std::from_chars`, so
  `ChatConfig.cpp` falls back to a classic-locale stream there.
- Overlap check: no Java-style chat replacement was identified on LeviMC or the QYCottage Discord
  `#plugins` forum. BedrockTools ships Chat Heads and Chat Timestamps, which hook the same
  text drawing, so test them side by side.

## 0.2.1 動作条件と復旧

LeviLauncher Android で JavaChat.mcmod または JavaChat.levipack の一方だけを導入。
同梱パックは全ワールドに適用される。手動パックを併用しない。
表示が消えた場合はランチャーで MOD を無効化して再起動する。
手動で導入した旧パックが残っていれば別途解除する。
MOD の config/config.json で HUD の位置・幅・透明度・フェード等を変更可能。
無効化はランチャー側で行う。UI パックはネイティブ側と独立して適用されるため、
初期化失敗時に自動解除される保証はない。
metadata/profile.json の versionName が 1.26.71.1 の場合のみ有効。
GuiMessage のオフセットは同版 arm64 用。署名が一致しない場合は起動を拒否。
停止待機上限は 500ms。解除失敗時は状態を保持して次の停止で再試行する。
NODELETE を設定しているため更新後はゲームプロセスを再起動する。
以下の実機検証は旧版の記録。0.2.1 の上書き更新・実機動作は未確認。

## Build environment

- NDK r28c: `%LOCALAPPDATA%\Android\Sdk\ndk\28.2.13676358`
- Configure and build (as BedrockTools does):

  ```sh
  xmake f -P . -y -p android -a arm64-v8a -m release --ndk=<ndk> --ndk_sdkver=28 --ndk_stdcxx=c++_shared
  xmake -P . -y
  ```

- Windows path limit: xmake clones dependency repositories with git, which fails with
  "Filename too long" under deep paths. Run with
  `GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.longpaths GIT_CONFIG_VALUE_0=true` instead of
  changing the global git config.
- Verified 2026-12-16: BedrockTools 1.5.17 builds with this setup into an ELF64 AArch64
  `libBedrockTools.so` and `BedrockTools.mcmod`.

## 2026-12-16 chat UI pack revision (verified in-game on 1.26.71.1)

- After signing in to Microsoft, normal chat sending is confirmed: Enter sends
  while Gboard is open, and the on-screen send arrow sends after the keyboard is
  dismissed. A synthetic tap on the symbol's drawn position while Gboard is up
  dismissed the keyboard instead of pressing the button (the vanilla bar behaved
  the same way in an earlier test), so the keyboard Enter key is the reliable
  path while typing.
- JavaChatHud.mcpack now also restyles the vanilla chat screen
  (ui/chat_screen.json):
  - hides the vanilla header (title and "Done"); close chat with Android Back
  - removes the full-screen dim (chat_background alpha 0) and keeps the world bright
  - Java-style bottom bar: 24px tall, 50% black, white text, custom white send
    arrow (textures/ui/jchat_send.png); no keyboard/gear buttons; tap the bar to
    raise the IME
  - the send button is inset from the screen edge (see below)
- Resource pack UI JSON is cached per pack UUID + manifest version. Editing ui
  files requires bumping header/modules version and world_resource_packs.json;
  re-entering the world loads the new JSON. A newly added texture file was only
  picked up after a full app restart (0.4.0 -> 0.5.0).
- On Xiaomi 13T (Android 15, MIUI) the landscape NavigationBar0 window covers
  the rightmost 142px while the IME is shown; taps there can activate Home. Keep
  buttons clear of that strip. The bar is now 100% - 96px wide (~190px inset) so
  the send arrow sits around x=2387, well left of the nav bar.
- Verified on device (1.26.71.1, LeviLauncher 1.7.1, test world BvsH9z4jL4k=):
  dark bar with white text while typing, white arrow, send via keyboard Enter and
  via arrow with keyboard hidden, close/open chat with Back, JavaChat HUD history
  after closing chat, no vanilla HUD duplicate, pack version 0.7.0.
- Still unverified: real finger tap on the send arrow while Gboard is visible,
  Japanese IME input, autocomplete popup position above the new bar, multiplayer.
- package.py now bundles every file under android/resource_pack/JavaChatHud.


## 2026-12-16 close button (0.8.0)

- The header is hidden, so there was no visible way to close the chat screen;
  back only hid the IME or did not feel discoverable. Added a white x button at
  the left of the input bar (textures/ui/jchat_close.png, pressed id
  button.menu_exit). Verified on device: tapping x closes the chat screen both
  with the keyboard hidden and with Gboard open.


## 2026-12-16 auto-bundled UI pack (mod 0.2.0)

- LeviLauncher Android's BundledResourcePackInstaller syncs resource packs placed
  in a mod at resources/minecraft_resource_packs/<pack>/ on launch: for enabled,
  loaded mods it copies each pack to <gameData>/resource_packs/levilauncher_rp_<uuid>
  and merges the pack id + version into <gameData>/minecraftpe/global_resource_packs.json.
  The JavaChat mod package now bundles JavaChatHud that way, so no manual
  resource-pack activation is needed.
- Removed the enable-1.26.70.txt gate from AndroidMod.cpp: the mod (and therefore
  its bundled UI pack) activates whenever the mod is enabled and loaded in
  LeviLauncher. Recovery: disable or uninstall JavaChat in LeviLauncher; the
  launcher removes the managed pack and its global_resource_packs.json entry.
- Verified on device (1.26.71.1, test world world_resource_packs.json = [] and
  no per-world pack folder): LeviLauncher created global_resource_packs.json with
  JavaChatHud [0,8,0] and resource_packs/levilauncher_rp_10eb0fb0-..., the mod
  logged HUD enabled with enable-1.26.70.txt deleted, the chat screen showed the
  dark bar with x / arrow, and a sent message appeared once in the JavaChat HUD.
- package.py now emits JavaChat.mcmod and JavaChat.levipack (same contents,
  including resources/minecraft_resource_packs/JavaChatHud); JavaChatHud.mcpack
  remains as a standalone manual pack for other setups.


## 2026-12-16 0.2.1 device verification

- Device: Xiaomi 13T (XIG04), Android 15, Google Play Minecraft 1.26.71.1,
  LeviLauncher 1.7.1, arm64-v8a. Test world マイ ワールド (BvsH9z4jL4k=).
- Deployed by extracting JavaChat.mcmod into mods/JavaChat with adb (mods_config
  enabled=true, no config.json). libJavaChat.so SHA-256 fcd2cea9...42c43.
- Confirmed: logcat "JavaChat: HUD enabled" on launch; resource pack was applied
  automatically (global_resource_packs.json JavaChatHud [0,8,1], managed folder
  resource_packs/levilauncher_rp_10eb0fb0-..., textures present) without the
  per-world world_resource_packs.json entry (left empty).
- Confirmed in game: chat opens with the dark Java bar (x on the left, white
  arrow on the right, hidden header); typing with Gboard and sending by the
  keyboard Enter key delivered a message; hiding the keyboard and tapping x
  closed the chat screen and the message appeared once at bottom-left in the
  JavaChat HUD, then faded out (delay 9 s + 1 s fade) as expected.
- Fade timing note: the fade timer counts from message receipt (add hook), even
  while the chat screen is still open. A message sent more than ~10 s before
  closing chat is already expired and will not show in the closed HUD; that is
  expected, not a capture failure.
- Recovery confirmed: setting JavaChat enabled=false in mods_config.json and
  launching made LeviLauncher remove the managed pack (global_resource_packs.json
  became [], resource_packs empty), the mod did not load, and opening chat showed
  the vanilla Bedrock chat screen (dim, 終了/チャット header, keyboard/gear buttons,
  grey input bar). Re-enabling restored the pack [0,8,1] and HUD enabled again.
- Not verified: importing/upgrading through the LeviLauncher UI (files were
  updated over adb), the unsupported-profile rejection path, hook detach failure
  retry on device, real finger tap on the arrow while Gboard is visible, Japanese
  IME composition, multiplayer, LeviLauncher 1.7.8 (1.7.1 used; update prompt
  cancelled).


## 2026-12-16 unsupported-profile rejection check

- Editing metadata/profile.json over adb does not test this path: LeviLauncher
  rewrites the file from its own stored profile on startup (versionName returned
  to 1.26.71.1 immediately).
- Tested instead with a temporary build whose supported() expects versionName
  "0.0.0-test" (device profile stayed 1.26.71.1), then restored the clean lib.
- Rejected as designed: logcat showed "JavaChat: Missing or unsupported profile;
  disable JavaChat and restart" and "Preloader: Failed to enable C++ lifecycle
  mod JavaChat", with no "HUD enabled". No hooks were installed and no JavaChat
  HUD overlay rendered in game (message sent, chat closed, nothing drawn at
  bottom-left).
- Failure-mode detail: the bundled resource pack is managed by LeviLauncher and
  is still applied when the mod rejects initialization (global_resource_packs.json
  kept JavaChatHud [0,8,1]). The chat screen therefore still shows the JavaChat
  input bar, and closed-state chat history is hidden because hud_screen.json
  suppresses the vanilla HUD chat while the native overlay is absent. Recovery is
  the same as documented: disable/uninstall JavaChat in LeviLauncher, which
  removes the managed pack and restores the vanilla chat screen/UI (verified
  earlier). NOTES line in 0.2.1 remains accurate that auto-recovery is not
  guaranteed on init failure.
- Clean 0.2.1 lib restored on device (SHA-256 fcd2cea9...42c43); device logs
  "JavaChat: HUD enabled" again with profile 1.26.71.1 and pack [0,8,1].

## 2026-12-17 Android 0.2.2 (local, not released)

- LeviLauncher Android v1.7.1 calls ModNativeLoader before BundledResourcePackInstaller.sync, then MinecraftActivity enables mods. Profile/config validation, resolution and hook installation now run in load. A failed load excludes the mod from loadedModIds. The callbacks remain passive until enable. This requires normal launcher sync and does not remove a separately installed manual pack. Disable the mod, remove any manual JavaChat pack and restart if necessary.
- WorldQueue invalidates prior producers at world exit. Only the UI history is cleared on the first draw of the next world.
- Target.hpp supplies the supported version to the native code and packager. The packager checks the binary for the version before writing the archive.
- The 500 ms deadline includes detach attempts. A synchronous unhook already in progress cannot be interrupted. On timeout retain installed flags for a later stop.
- ARM64 release build, 458 core tests, host lifecycle/world/drain tests and package tests passed. mcmod SHA-256 920e2b375bbd3b58f311de08993c22609358dbbb9a2bf7019e4fe64094f9013c.
- No online adb device. Pending on 1.26.71.1: upgrade 0.2.1 via launcher, verify HUD once, restart with enabled=false in config and verify vanilla chat returns, restore config, switch worlds and verify first message. Earlier device results apply only to older versions.

## 2026-12-20 Android UI 0.8.5 / mod 0.2.2
Device 1.26.71.1 updated via adb, backed up in mod-backups. SO 85d666d0, chat JSON 16cb5698, HUD enabled 10:54:30. Input width 62%, /g shows gamerule and msg without descriptions. ADB tap did not insert candidate. No release.

## 2026-12-26 Android 0.2.3 / pack 0.9.0 (unreleased)
XIG04, 1.26.71.1, com.mojang.minecraftpe. Backup mod-backups/JavaChat-20261226-001433. New touch list, 30-unit rows, original collection indices, separate send area. Package SHA-256 6f97237a3435df752060f9a2e3491f4185c8c7dcd89b405d5ecb60222679ea48. ARM64 build and 458 core tests, world/drain/lifecycle and package checks passed. All nine deployed hashes match. Device locked. Pending launch/HUD log, /g tap with Gboard, scroll, long names, IME composition and real touch sizing. If chat fails disable JavaChat in launcher and restart.

## 2026-12-26 Android 0.2.4 / UI 0.9.2 (PC-only, unpublished)
No device operations or network play. Never join servers or friends for testing. Use only a user-selected local test world after permission.
Removed typed-only candidate text, bound candidate and button to the same slot, marked prefix rows and shortened long command labels. Windows controller offsets are not portable.
ARM64 build, 458 core checks, lifecycle/drain/world, package and mobile_ui_test.py passed. Tests evaluate generated expressions under Python string semantics, not the game UI engine. Pending: real collection data, tap/scroll, Gboard composition, rendering and frame time. Package SHA256 4b07df63c721dc3419d70a2e462c9c2dac0ace87d8ee1c3de20ac001e8ad5f02.

## 2026-12-26 Android 0.2.5 / UI 0.9.3 (PC only)
Use the auto_complete grid and collection_details in game order. No fixed slots or prefix regrouping. Center the input strip and hide history during slash input.
ARM64, package, UI expression/layout, world/drain/lifecycle and 458 core checks passed. SHA256 5233390E9B74C5F66396EE9D24584F5653AA4B955C28D36C6A16BBAF9541515A.
Not deployed. Device rendering, focus, scroll and insertion pending user testing. Never join servers or friends.

## 2026-12-26 Android 0.2.6 / UI 0.9.4 (deployed, candidates missing)
All nine hashes matched and the HUD started, but /g showed no candidates (user report). Same for 0.2.5. The PC tests passed on both, so they did not cover this.

## 2026-12-26 Android 0.2.7 / UI 0.9.6 (built, not deployed)
- Review by Opus 5.6: 0.2.5/0.2.6 replaced the game's candidate grid (100% height) with a content-height grid in a scrolling panel. Likely cause: #get_grid_size reports how many rows fit, so height and rows waited for each other. Hypothesis until 0.2.7 shows candidates on the device.
- Candidates use the game's auto_complete_panel again, as in 0.2.2. The pack only sets position, size and the row template. Do not define a grid, bindings, controls or visibility for commands_panel.
- Candidate scrolling is dropped for now. Rows are 19 units (about 32dp on XIG04, was 14 / 23dp): 48dp rows would leave two above the keyboard. The 0.2.2 screenshot shows one blank row under the candidates, supplied by the game; it is kept because its use is unknown.
- Label offsets are those of 0.2.2. The device behaves as if ' - ' were trimmed to '-', so names and values with a hyphen inside may be cut on screen (the inserted value is not affected). Values starting with '-' are shown whole.
- Blank rows hide only their background. Pressed/focused rows are tinted, one label set per row. The button keeps the mappings inherited from common.button. Input bar layer is back to 2.
- History and its unread button hide for "/" and while the text contains "@".
- mobile_ui_test.py takes a package path, rejects 0.2.6 and evaluates labels with and without trimmed constants. package_test.py runs it on a fresh build.
- Tap with the keyboard open: a synthetic tap closed the keyboard instead of pressing a button, also on the vanilla bar (2026-12-16). Check a finger tap with the keyboard open and closed separately.
- If candidates are still missing, install 0.2.2 unchanged before editing the JSON again.
- Deployed 2026-12-26 10:42 to XIG04 (1.26.71.1) over wireless adb, game closed. All nine hashes match, mods_config.json unchanged. Backup mod-backups/JavaChat-20261226-104244 (0.2.6). Package SHA-256 6d74fffd. In-game check by the user is pending.

## 2026-12-26 0.2.7 on the device (user report)
/g shows candidates, so the grid cause above is confirmed. Tapping a candidate did nothing. The list covered too much of the screen, the JavaChat HUD was drawn over the vanilla history, sent messages appeared late and the new-messages button stayed on.

## 2026-12-26 Android 0.2.8 / UI 0.9.7 (deployed 11:01, in-game check pending)
- messages_panel and new_messages_button only move. 0.2.7 replaced their bindings and hid them during "/"; likely cause of the permanent button and the late messages (#scrolled_to_end).
- Candidates: 160 x 64 units at most, 16-unit rows, opaque. Dragging on them can still move the history behind.
- Candidate button acts on touch down with button_up_right_of_first_refusal. The history scroll view and the text box deselect both act on the same touch. Hypothesis, not verified.
- ScreenTracker replaces the single typing flag: a previous chat screen may be destroyed after the next one opens. Hypothesis. logcat tag JavaChat prints "chat screen opened/destroyed, open=N" (no chat content) to check it.
- The closed HUD still waits for the destructor of the last chat screen.
- ARM64 build, 458 core tests (rebuilt with -DNOMINMAX), screen/world/lifecycle/drain and package tests passed. Nine hashes match. Backup mod-backups/JavaChat-20261226-110121 (0.2.7). Package SHA-256 242c2951.

## 2026-12-26 0.2.8 on the device (user report)
Tapping still did nothing, the texts still overlapped, sent messages were late, the history had no background and could be scrolled off the screen. The ScreenTracker and touch priority changes did not fix anything and are gone.

## 2026-12-26 Android 0.2.9 / UI 0.9.8 (deployed 13:18, in-game check pending)
Found in libminecraftpe.so 1.26.71.1 (names are hashed with 32-bit FNV-1a):
- #is_autocomplete_suggestion returns false unless controller+0xA3B is set. That is the constructor's third flag, which the developer console passes as 1. The game's candidate button is bound to it, so in the normal chat it is never visible and cannot be tapped. This is why every version failed. The button now follows the row text.
- button.click_autocomplete (0x9231fe8) reads #collection_index and calls 0x92b1f0c, which writes the text at controller+0x9F8. It does not test 0xA3B. Keep collection_details on the button.
- Row order: blank rows, candidates, one separator, usage lines. "..." marks a cut list.
- ScreenView: tree +0x50. UIControl: position +0x10 (stale while bit 0 of +0x18 is set), flags +0x18, name +0x20, size +0x40, children +0x90.

Decisions:
- The history is drawn by the mod in both states, in ScreenView::render: before chat_screen (below the candidates), after hud_screen. The game's history and unread button are hidden by the pack, so two fonts cannot overlap. If the native part fails, no history is visible: disable the mod in the launcher.
- HudGate replaces the open/destroy hooks. The HUD returns one frame after chat_screen is no longer drawn.
- History drags are taken from the game only while the history can scroll, never on the candidates or the bar.
- Input bar (user request): bottom edge, full width, 16 units. Buttons on the right, 30 units from the edge, because the navigation bar covers 142 px there while the keyboard is open.
- mobile_ui_test.py: the centred-bar and keep-the-game's-history conditions were replaced because the design changed.

Checks: ARM64 build, 458 core tests, overlay/world/drain/lifecycle, UI and package tests. New signatures match once each. Nine hashes match, mods_config.json unchanged. Backup mod-backups/JavaChat-20261226-131800 (0.2.8). Package SHA-256 2b96f7e0.
logcat tag JavaChat: "chat screen shown" and "chat bar <top>..<bottom> of <w>x<h>" (no chat content).
Not verified on the device: everything drawn or tapped, whether the keyboard stays open after a candidate tap, Gboard composition after an insertion.

## 2026-12-26 0.2.9 on the device (user report)
On a server the Bedrock chat and the JavaChat chat both appeared. adb had no log of that chat screen; which of the two causes below applied is not known.

## 2026-12-26 Android 0.2.10 / UI 0.9.9 (deployed, in-game check pending)
Found in libminecraftpe.so 1.26.71.1:
- composeFullStack (0xc7095b0: manager, output, global, level) stacks level packs first, then the player's global packs (only if manager+0x16a is set), so a server pack that defines chat or HUD UI wins over JavaChat's. PC JavaChat pins its pack for the same reason; Android had no such step.
- PackInstance is 0x108 bytes. 0x11ab22d4 returns its pack UUID. compose+0xb4 calls the vector insert (copy), compose+0x134 calls the duplicate removal that keeps the first entry. manager+0x50 is the stack in use.
- 0x9daeb28 creates one HUD chat line (chat_item_factory / chat_grid_item), independent of any UI pack.

Decisions:
- The UI pack is moved to the top after each composition of the stack in use (src/PackPin.hpp). If the server switched the player's packs off, that is respected and nothing is added.
- HUD chat lines are not created while the mod is active, so a server's HUD layout cannot show them.
- If the visible chat screen contains messages_panel (UI pack not in use), JavaChat does not draw over it: the game's chat is shown alone.
- Logs: "UI pack was at N of M packs (own list: ...)", "The game's chat screen is in use".
Byte order of the stored UUID was not proven; all orders are accepted. "own list: -1" in the log would mean the id was not recognised.

Checks: ARM64 build, 458 core tests, overlay (with pack order)/world/drain/lifecycle, UI and package tests. New signatures match once each. Hashes match. Backup mod-backups/JavaChat-20261226-194950 (0.2.9). Package SHA-256 65c3f0db.
Not verified: joining a server, everything drawn or tapped.

## 2026-12-27 0.2.10 on the device (user report and log)
Tapping a candidate now inserts it. The UI pack was recognised ("own list: 0 of 1", top of 65 packs). Complaints: the black box of a message is too wide, the input touch area is too small, the candidates overlap the history. Whether the double chat on servers is gone was not stated.

## 2026-12-27 Android 0.2.11 / UI 0.9.10 (deployed, in-game check pending)
- The black box ends just past the longest visible line (at most the configured 320 units). While the chat is open the edge only grows. Text wrapping still uses the full width.
- While the command list has a row with text, the history is not drawn and does not take drags (user request, same as the game). Log: "candidates shown, history hidden".
- The input box control is 32 units high, the visible bar stays 16. It grows upwards because the bar touches the screen edge. Candidates are on a higher layer and keep their taps; history drags start above the box. The two buttons are unchanged.
- mobile_ui_test.py: "input box height = bar height" was replaced by "twice the bar, text centred in the bar" because the request changed the design.
Checks: ARM64 build, 458 core tests, overlay/world/drain/lifecycle, UI and package tests. Hashes match, mods_config.json unchanged. Backup mod-backups/JavaChat-20261227-082808 (0.2.10). Package SHA-256 ff637c5a.

## 2026-12-27 0.2.11 on the device (user report)
The double chat on servers is gone (fixed by 0.2.10). The box width is good but should start at the screen edge. The input touch area should be another 1.5 times larger. The history hides for candidates, but candidate texts overlap and descriptions are cut.

## 2026-12-27 Android 0.2.12 / UI 0.9.11 (deployed, in-game check pending)
- Candidate rows have one label with the whole "name - description" text. The 33 labels per row and scripts/mobile_ui.py are gone. Likely cause of the overlap (not observed): '%.Ns' counts bytes, so cutting inside a Japanese character broke the comparison and a second label with the full text appeared.
- The list may use the full width; each row's background is only as wide as its text. Still 4 rows of 16 units. Usage lines longer than the screen are cut at the right edge.
- Input touch area 48 units (visible bar 16). History and candidates start at x = 0 (leftOffset is 0 when there is no config.json).
- mobile_ui_test.py: the name-only label checks and the 16 % area limit were replaced because descriptions are shown now.
Checks: ARM64 build, 458 core tests, overlay/world/drain/lifecycle, UI and package tests. Hashes match, mods_config.json unchanged. Backup mod-backups/JavaChat-20261227-084717 (0.2.11). Package SHA-256 33a8d96f.

## 2026-12-27 Android 0.2.13 / UI 0.9.12
XIG04, 1.26.71.1. 9 hashes matched. Backup mod-backups/JavaChat-20261227-104044. mcmod 6bd69ba0. Not launched.
ChatSend 0x92091ac called by button and tick, previews non-command input for up to 2 s. Matching incoming suffix only removes the preview, never the authoritative line.
ChatChoice 0x9231fe8 reads callback+8 and controller+0x9f8. ChatRefresh 0x9209040 checks +0xb15 and syncs the input next tick. All three signatures unique in the reference SO. Only a tapped /gamemode adds a separator. Grid still 4 rows pending approval.
DeleteRepeat uses Android UI looper and focused textInputWidget for DEL holds (450 ms, 75 ms, max 4 s). IME paths without held key events unverified. ARM64 build, core 458, overlay/world/drain/lifecycle and package tests passed. Pending user check of all three behaviors. Do not join servers.

## 2026-12-27 Android 0.2.14 / UI 0.9.13
Standard candidate grid capped at 8 rows of 16 units, still limited by available height minus 20. Layout tests reject 0.2.13 and pass 8 sizes including 147/148 boundary. ARM64, core 458, host and package tests passed. XIG04 all 9 hashes matched. Backup mod-backups/JavaChat-20261227-105406. Pending user check of /gamemode suggestions and touch in game.

## 0.2.15 / UI 0.9.14
No ellipsis on local sends. First standard matching echo supplies the name for subsequent previews in the same world. Candidate backgrounds joined without moving tap targets. ARM64, overlay, package, host and core tests passed. XIG04, nine hashes matched, backup mod-backups/JavaChat-20261227-211732. Not launched.

## 0.2.16 Android 1.26.71.1
LocalPlayer tick copies player name at 0xB40 (same build as Neat Android) once per world. Invalid or missing name retains the echo fallback. XIG04 nine hashes matched, backup mod-backups/JavaChat-20261227-213559. Core 458, host and package tests passed. Pending device check for Local player name ready and first chat.

## Android 1.0.0
User confirmed 0.2.16 on XIG04. The Android release keeps its native binary and UI files byte-for-byte, updating only the two manifests. Tag android-v1.0.0 on android-port. Windows versions are independent. ARM64 rebuild, 458 core tests, host and package checks passed.
SHA-256 JavaChat-Android-1.0.0.mcmod c5a1afea5f3ee9a37dd0088245dde66e4460419fad7f2338fa8b12fc8a2fd72d

## 1.3.0
Windows feature release (ModMenuBE page, name highlight, chat filter). The Android package keeps the 1.2.5 native binary and UI files byte-for-byte and only updates the manifest version, because lip.toml has one version for both platforms. The shared core changes are not in that binary.
