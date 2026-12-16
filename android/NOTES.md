# JavaChat for Android: porting notes

## Decisions (2026-12-16)

- Target: Minecraft Bedrock **1.26.70** (arm64-v8a) on LeviLauncher Android. This matches the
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

## Phase 1 scope

Java-style chat history on the HUD only: capture messages, draw the bottom-left overlay with
fade-out, hide the vanilla HUD chat. Keep the vanilla chat screen for typing (soft keyboard,
send button). Touch scrolling and the command suggestion popup come later.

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

## Still needed

- An Android device with LeviLauncher and Minecraft 1.26.70, connected over USB debugging.
  Signatures and offsets can only be confirmed in game.

## ARM64 preview (2026-12-16)

Run both xmake commands above from android/ with Python 3 on PATH. The explicit
-P . prevents selection of the Windows project. Output: build/android/arm64-v8a/release/.
The ABI references and the original nine patterns match QYCottage/BedrockTools
4e44324d215987e1bef5cbe249151c844b678d1d. See THIRD_PARTY_NOTICES.md.

Install JavaChat.mcmod only on a 1.26.70 test instance. On first launch it is off.
Exit, change enable-1.26.70.txt in the mod config directory to on, and restart.
Check adb logcat -s JavaChat for HUD enabled or resolution failures. First use a
local test world. Check messages, wrapping, fade, touchscreen input and send,
menus, world changes, chat visibility/filter settings and BedrockTools conflicts.
Only after confirming the overlay, optionally activate JavaChatHud.mcpack to
hide the vanilla HUD copy. This pack works independently, including if hooks fail.
To recover, deactivate the pack first, then turn the flag off or disable the mod.

Verified on PC: Windows shared logic tests 458/458, NDK release build, 16 KiB
ELF segment alignment and archive contents. Initial build had no device attached. No runtime
version API check beyond the launcher manifest and unique signature matching.
The overlay uses the UI finish pass with an active-player gate. It may
appear in menus or show messages before final game filtering. Do not use on public servers until visibility/filter behavior
is verified. No touch history scrolling or custom input in this preview.


## 2026-12-16 実機検証

XIG04、LeviLauncher 1.7.1 の Google Play インスタンス 1.26.71.1。
既存の enable-1.26.70.txt は互換性のため共通。初回のフォント取得方式では
受信しても HUD が描画されず、内蔵の drawDebugText と共通の文字幅推定に変更。
NormalTick / LevelDtor で退出後の表示を抑止。追加の定義も上記 BedrockTools 由来。
テスト用のローカルワールドだけに JavaChatHud を適用。日本語のコマンド応答が
左下のみに表示され、タッチ入力と退出後の履歴消去を確認。通常発言はサインインが必要。
他のワールドでは標準 HUD と重複しうる。1.26.70、長文、日本語 IME 確定、
マルチプレイ、フィルタリング、他 MOD との共存は未検証。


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
