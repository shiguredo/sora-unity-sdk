# NOTICE.md に protobuf / protoc-gen-jsonif と libwebrtc 依存の帰属表示を追加する

- Priority: Medium
- Created: 2026-08-27
- Branch: update/notice-add-dependencies
- Polished: 2026-12-03

## 目的

リポジトリ直下の `NOTICE.md` に、protoc と protoc-gen-jsonif から生成され SDK パッケージ（`SoraUnitySdk.zip`）に含まれて再配布される生成コードの帰属表示（protobuf は BSD-3-Clause、protoc-gen-jsonif は Apache-2.0）を追加し、libwebrtc に静的リンクされて再配布される主要な依存ライブラリ（boringssl / libyuv / opus）の列挙も追加する。

## 現状

リポジトリ直下の `NOTICE.md` は `# WebRTC` / `# Boost C++ Libraries` / `# Sora C++ SDK` のライセンス文言のみを収録している。

一方、ビルド時には `protoc` と `protoc-gen-jsonif` を利用して以下の生成コードが `SoraUnitySdkExamples/Assets/SoraUnitySdk/Generated/` に出力される（`CMakeLists.txt` の `sora_conf.json.h` ターゲット。`SoraUnitySdkExamples/.gitignore` によりコミット対象外のため、生成物はリポジトリには含まれない）。

- `SoraUnitySdkExamples/Assets/SoraUnitySdk/Generated/Jsonif.cs`
- `SoraUnitySdkExamples/Assets/SoraUnitySdk/Generated/SoraConf.cs`
- `SoraUnitySdkExamples/Assets/SoraUnitySdk/Generated/SoraConfInternal.cs`

これらは `run.py package`（`_package()`）で `_package/SoraUnitySdk/SoraUnitySdk/` にコピーされ、CI の `package` ジョブで `SoraUnitySdk.zip` として再配布される。生成コードには protobuf の runtime 依存はない（`Jsonif.cs` は `UnityEngine.JsonUtility` を使い、`SoraConf.cs` / `SoraConfInternal.cs` は protobuf の型を参照しない）が、生成に `protoc` 25.9 と `protoc-gen-jsonif` 0.13.0 を使っていること、および `Jsonif.cs` が protoc-gen-jsonif の生成物であることを明記しておく。

さらに libwebrtc（`DEPS` の `WEBRTC_BUILD_VERSION` で指定される prebuilt バイナリ）には boringssl / libyuv / opus 等の third_party ライブラリが静的リンクされているが、`NOTICE.md` には触れられていない。パッケージ内の `SoraUnitySdk/Plugins/SoraUnitySdk/ios/libwebrtc.a` のオブジェクト一覧に `webrtc_libyuv.o` / `opus*.o` / `ssl_*.o` が含まれることを確認済み。なお、openh264 はこの libwebrtc に含まれていない（webrtc-build の README で、提供するビルド済みバイナリには H.264 と H.265 のコーデックが含まれないことが明記されている。`libwebrtc.a` にも openh264 のオブジェクトは含まれない）。Sora C++ SDK も OpenH264 を動的ロード（`dlopen` / `LoadLibrary`）で使用するため、SDK パッケージに同梱されない。

## 設計方針

- リポジトリ直下の `NOTICE.md` を編集する（`run.py package` がこのファイルをパッケージへコピーする）
- 既存の `# WebRTC` / `# Boost C++ Libraries` / `# Sora C++ SDK` の記述は変更せず温存する
- `NOTICE.md` に protobuf の帰属表示を追加する
  - `DEPS` の `PROTOBUF_VERSION` は `25.9`
  - ライセンスは BSD-3-Clause
  - 上流は <https://github.com/protocolbuffers/protobuf>、ライセンスは <https://github.com/protocolbuffers/protobuf/blob/v25.9/LICENSE>
- `NOTICE.md` に protoc-gen-jsonif の帰属表示を追加する
  - `DEPS` の `PROTOC_GEN_JSONIF_VERSION` は `0.13.0`
  - ライセンスは Apache-2.0
  - 上流は <https://github.com/melpon/protoc-gen-jsonif>、ライセンスは <https://github.com/melpon/protoc-gen-jsonif/blob/master/LICENSE>
- libwebrtc に静的リンクされ再配布される主要依存の帰属表示を追加する。対象は boringssl / libyuv / opus とし、既存の `# WebRTC` とは別の独立した見出し（例: `# libwebrtc の third_party ライブラリ`）に列挙する
  - boringssl: Apache-2.0（<https://boringssl.googlesource.com/boringssl/+/HEAD/LICENSE>）
  - libyuv: BSD-3-Clause（<https://chromium.googlesource.com/libyuv/libyuv/+/HEAD/LICENSE>）
  - opus: BSD-3-Clause（<https://chromium.googlesource.com/chromium/deps/opus/+/HEAD/COPYING>）
  - 根拠は libwebrtc の `include/third_party/boringssl/src/include` / `include/third_party/libyuv/include` と、パッケージ内の `libwebrtc.a` のオブジェクト一覧
- 各依存のライセンス条項全文を書くと肥大化するため、依存の一覧とライセンス種別および上流 LICENSE の URL を明記し、詳細は上流の LICENSE を参照する記述にとどめる

## 完了条件

- リポジトリ直下の `NOTICE.md` に protobuf / protoc-gen-jsonif の帰属表示が追加されている
- リポジトリ直下の `NOTICE.md` に libwebrtc 経由の再配布依存（boringssl / libyuv / opus）の一覧が追記されている
- 各依存のライセンス種別と上流 LICENSE の URL が明記されている
- 既存の `# WebRTC` / `# Boost C++ Libraries` / `# Sora C++ SDK` の記述は温存されている
- `python3 run.py package` で `_package/SoraUnitySdk/SoraUnitySdk/NOTICE.md` に追加内容が含まれている
- `CHANGES.md` への追記は行わない（`shiguredo-changelog` の `.md` 非反映ルールによる）
