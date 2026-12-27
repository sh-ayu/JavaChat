# JavaChat for Android

[日本語](#日本語) · [Download v1.0.0](https://github.com/sh-ayu/JavaChat/releases/tag/android-v1.0.0)

Java-style chat for **Minecraft Bedrock 1.26.71.1**, **Android ARM64**, and **LeviLauncher**. Tested on XIG04. No LeviLamina installation is needed.

1. Download the Android `.mcmod` file from the linked release.
2. Import it in LeviLauncher and enable JavaChat for the 1.26.71.1 profile. Remove any older manually installed JavaChat UI pack. The mod includes its own pack.
3. Restart the game. Open chat, type `/g` and tap a suggestion. The available commands depend on world permissions.

Drag the history to scroll. The bottom input bar stays thin and has an enlarged touch area. The list fits up to eight rows above the keyboard. Outgoing text appears locally before the server responds. The server can still reject or reformat it.

If chat disappears or the game fails to start, disable JavaChat in LeviLauncher and restart. Other chat UI packs may conflict. Use the launcher to disable the mod so its UI pack is also removed.

## 日本語

**Minecraft 統合版 1.26.71.1・Android ARM64・LeviLauncher** 対応。XIG04 で動作確認済みです。LeviLamina は不要です。

1. [Android 版リリース](https://github.com/sh-ayu/JavaChat/releases/tag/android-v1.0.0)から `.mcmod` をダウンロードします。
2. LeviLauncher にインポートし、1.26.71.1 のプロファイルで JavaChat を有効にします。UI パックは同梱しています。以前に手動で追加した JavaChat のパックは解除してください。
3. ゲームを再起動します。コマンドを使えるワールドでチャットを開き、`/g` と入力して候補をタップします。

履歴はドラッグでスクロールできます。画面下端の細い入力欄は、少し上をタップしても反応します。候補はキーボードの上に最大8行表示されます。送信した発言は端末に先に表示され、サーバー側で拒否されたり、表示形式が変わったりすることがあります。

チャットが消えた場合や起動できない場合は、LeviLauncher で JavaChat を無効にして再起動してください。他のチャット用 UI パックと競合する場合があります。

## Build

From the `android` directory with Python 3, xmake and Android NDK r28c installed, run

```sh
xmake f -P . -y -p android -a arm64-v8a -m release --ndk=<ndk-path> --ndk_sdkver=28 --ndk_stdcxx=c++_shared
xmake -P . -y
python tests/package_test.py
python tests/mobile_ui_test.py
```

The package is written to `build/android/arm64-v8a/release/JavaChat.mcmod`. See [third-party notices](THIRD_PARTY_NOTICES.md).
