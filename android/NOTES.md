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
