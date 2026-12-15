# JavaChat for Android: porting notes

## Decisions (2026-12-16)

- Target: Minecraft Bedrock **1.26.70** (arm64-v8a) on LeviLauncher Android. This matches the
  Android mod scene (BedrockTools, Uranium Client, LHolo) and lets us reuse known signatures.
- Loader: **preloader-android** (`LiteLDev/preloader-android`), packaged as a `.mcmod`
  (`"type": "preload-native"`). LeviLamina has no Android release, and the Android variants of
  LHolo, Arke and Sodium+ do not depend on it.
- Hooks: ARM64 byte signatures plus manual offsets. BedrockTools (MIT,
  `QYCottage/BedrockTools`) already has the ones phase 1 needs; credit it when they are reused:
  `MinecraftUIRenderContextFinish`, `MinecraftUIRenderContextDrawText`,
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
The ABI references and all nine patterns match QYCottage/BedrockTools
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
ELF segment alignment and archive contents. No device attached. No runtime
version API check beyond the launcher manifest and unique signature matching.
The overlay uses the current UI text pass, not an explicit world/HUD signal.
It may appear in menus, miss frames without text, or show messages before final
game filtering. Do not use on public servers until visibility/filter behavior
is verified. No touch history scrolling or custom input in this preview.
