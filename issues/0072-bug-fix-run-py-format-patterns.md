# run.py の _format パターンに .mm と .cc を追加する

- Priority: Medium
- Created: 2026-08-27
- Branch: feature/fix-run-py-format-patterns
- Polished: 2026-12-03

## 目的

`run.py` の `_format` 実装が `src/**/*.h` と `src/**/*.cpp` しか clang-format 対象にしていないため、`.mm` と `.cc` の 3 ファイルが恒久的に整形対象から抜けている問題を解消する。

## 現状

`run.py` の `_format` 内のパターン列挙には `src/**/*.h` と `src/**/*.cpp` のみが並んでいる。

これにより次の 3 ファイルは `python3 run.py format` を実行しても永久に clang-format の対象にならない。

- `src/unity_camera_capturer_metal.mm`
- `src/mac_helper/ios_audio_init.mm`
- `src/android_helper/jni_onload.cc`

`.clang-format` には ObjC 用のセクションが定義されているのに、対象ファイルが除外されているため活かせていない。フォーマット規約の徹底が形骸化している。`.github/workflows/build.yml` は `python3 run.py format` を実行していないため、CI でもこの欠落は検出されない。

リポジトリの `.clang-format` 設定で、clang-format 18.1.8 と 23.1.5 を使って現行の 3 ファイルを整形した結果は次のとおり。

- `src/unity_camera_capturer_metal.mm` と `src/mac_helper/ios_audio_init.mm` には、末尾の `}` を `}  // namespace sora_unity_sdk` にする差分が出る
- `src/android_helper/jni_onload.cc` は既に整形済みで差分が出ない

既存の `.h`/`.cpp` のうち 9 ファイルには現行のパターンでも整形差分が出る。これらの整形は本 issue の対象外とし、`issues/0096-fmt-format-existing-h-cpp.md` で扱う。

## 設計方針

- `run.py` の `_format` の `patterns` に `src/**/*.mm` と `src/**/*.cc` を追加する。`src/**/*.mm` は `src/unity_camera_capturer_metal.mm` のような `src/` 直下のファイルにも一致する
- `python3 run.py format` を実行し、`.mm` の 2 ファイルに整形差分が出ることを確認し、その整形結果を同 PR に含める。`src/android_helper/jni_onload.cc` は差分が出ないことを確認する
- `python3 run.py format` はパターン全体を書き換えるため、既存の `.h`/`.cpp` に出る整形差分は本 issue の対象外とし、`git checkout` で元に戻して PR に含めない
- `.clang-format` は変更しない。clang-format は `.mm` を `Language: ObjC` として扱い（`clang-format --dump-config --assume-filename=src/unity_camera_capturer_metal.mm` で `Language: ObjC` が返ることを確認済み）、ObjC セクションの設定で整形する。ObjC セクションと Cpp セクションは同一の設定であり、`.mm` の整形のために追加の設定は要らない

## 完了条件

- `run.py` の `_format` の `patterns` に `src/**/*.mm` と `src/**/*.cc` が含まれている
- `python3 run.py format` の対象に上記 3 ファイルが含まれ、`src/unity_camera_capturer_metal.mm` と `src/mac_helper/ios_audio_init.mm` が整形されている
- 上記 3 ファイルに対して `clang-format --dry-run --Werror` が成功する（整形済みで差分が無い）
- 本 issue の対象外である既存の `.h`/`.cpp` に整形差分が残っていない（`git diff` に出ていない）
- `CHANGES.md` の `## develop` の `### misc` に `- [FIX] run.py の _format パターンに .mm と .cc を追加する` を追記し、その次の行に担当者を `  - @ユーザー名` の形式で書く
