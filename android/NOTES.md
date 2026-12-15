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
- Overlap check: no Java-style chat replacement exists on LeviMC or the QYCottage Discord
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
  xmake f -y -p android -a arm64-v8a -m release --ndk=<ndk> --ndk_sdkver=28 --ndk_stdcxx=c++_shared
  xmake -y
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
