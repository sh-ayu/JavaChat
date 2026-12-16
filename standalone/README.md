# JavaChat Standalone 試作版

Windows x64 の LeviLauncher で分離を有効にした Minecraft 1.26.60.5 / 1.26.70.3 用。
LeviLamina と外部 PreLoader は不要。既存の JavaChat と併用しない。

## 導入と復旧

1. 対象インスタンスを一度起動して終了する。MOD管理から JavaChatStandalone.mcmod
   または JavaChatStandalone.dll のどちらか一つを preload-native として導入する。
2. 起動して「設定 → グローバル リソース」で JavaChat Standalone を有効化する。
   一覧に出ない場合は再起動し、mods/JavaChatStandalone/standalone.log を確認する。
3. チャットの左下表示、折り返し、フェード、履歴、入力、送信、座標との共存を確認する。
4. 表示を戻すには先にグローバル リソースでパックを無効化し、その後 MOD を無効化する。
   DLL を削除しても生成済みのパックは残る。ゲームが起動しない場合は終了後に
   Minecraft Bedrock/Users/Shared/games/com.mojang/resource_packs/JavaChatStandalone
   だけを resource_packs の外へ移動する。

## 実装範囲

DLL は同じフォルダに standalone.json を生成し、起動ごとに設定を読み込む。
値は GUI 座標、秒、透明度は 0〜1。変更後は再起動する。enabled=false は空の UI 定義に戻す。
設定が壊れていた場合は前回の生成結果を残す。パックの有効化順序は変更しない。
HUD は左下に移し、開いたチャットは背景を透明にして履歴の幅と高さを変更する。
0.2.0 では MinHook (BSD-2-Clause) によるネイティブフックを導入し、以下を DLL 単体で実装した。
- ChatScreenController::_sendChatMessage フックによる Enter 送信後の自動クローズ (autoCloseOnSend)
- GuiData::_addMessage フック + ChatHistory 共通コアによるリアルタイム受信・自動折り返し・重複集約・フェード
- MinecraftUIRenderContext::cleanup フック + drawText(string_view) によるピクセルフォントでの左下チャット描画
- JavaChatUI 準拠の入力バー（Tab / Shift+Tab 補完、上下履歴、単一 Esc クローズ、$font_type: default）
未対応バージョンや解決失敗時は該当フックを安全にスキップする。
LeviLamina 版固有の履歴検索、/locate 座標コピー、ChatHeads 連携、/jchat コマンドは未実装。
同じ UI を変更する別パックとの互換性、ゲーム内の描画・入力は未確認。

## ビルド

Windows x64、Python 3、LLVM (clang-cl, llvm-rc, llvm-readobj)、MSVC と Windows SDK を用意し、
リポジトリ直下で python standalone/build.py を実行する。成果物は build/standalone/。
テストは一時フォルダの模擬ホストで実際の DLL を読み込み、バージョン判定とパック生成を検証。
ゲーム本体やインスタンスへの配置は行わない。

UI 定義の照合元は Mojang/bedrock-samples v1.26.60.5 と v1.26.70.3 の
resource_pack/ui/hud_screen.json および chat_screen.json。元ファイルは同梱しない。
