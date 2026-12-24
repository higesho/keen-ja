# コマンダー・キーン 日本語化プロジェクト

Commander Keen（コマンダー・キーン）を日本語で遊べるようにする、非公式のファンメイド日本語化プロジェクトです。
Steam で販売されている版の 5 作に対応しています。
開発元・販売元とは関係ありません。

- サイト（作品の紹介・入れ方）: https://higesho.github.io/keen-ja/
- ダウンロード: [リリース](https://github.com/higesho/keen-ja/releases)

## 作品一覧

| 作品 | 状態 | ダウンロード |
|---|---|---|
| コマンダー・キーン エピソード 1〜5（Commander Keen） | 公開中 | [CommanderKeen_JP.zip](https://github.com/higesho/keen-ja/releases/tag/keen-v1.0) |

入れ方と外し方は、サイトをご覧ください。
パッチは、ゲームのファイルを書き換えません。配布物には原作のプログラムやデータは入っていません。

## ソース

`src/` は、日本語化 DLL（ゲームに同梱の DOSBox に置く `winmm.dll`）のソースです。Visual Studio 2022 の `build.bat` でビルドします（`build.bat test` は確認用の版）。訳文、日本語の字形、絵の差分をまとめたデータは含めていません。

DLL は DOSBox とゲームの中の位置を固定値で持たず、起動時に `sigs.h` と `gsigs.h` のパターンで探します。

## ご意見・誤訳の報告

誤訳や不自然な訳に気づいたら、Issues で教えてください。

## クレジット・権利

- Commander Keen の権利は原作の権利者にあります。ゲームの画像・文章の権利は原作の権利者にあります。
- 文字の表示には、東雲フォント（古川泰之 / efont、パブリックドメイン）、美咲フォント（Copyright(C) 2002-2021 Num Kadoma）の美咲ゴシック第2、BIZ UDゴシック（Copyright 2022 The BIZ UDGothic Project Authors、SIL Open Font License 1.1）を使っています。
