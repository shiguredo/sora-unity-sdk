# src/sora.h と src/sora.cpp の死抽象と未使用 include を削除する

- Priority: Low
- Created: 2026-08-27
- Branch: fmt/remove-sora-h-dead-code
- Polished: 2026-12-03

## 目的

`src/sora.h` に残っている死抽象、未初期化 / 未使用のメンバ、`src/sora.h` 自身では使っていない include を整理し、`src/converter.cpp` の未使用 include も併せて掃除する。`#include <thread>` は `src/unity_audio_device.h` が `std::thread` / `std::this_thread` を使用しているため、`src/sora.h` から削除したうえで `src/unity_audio_device.h` へ移動する。

## 現状

`src/sora.h` と `src/sora.cpp` には次の死コードが残っている。

- `struct CapturerSink : webrtc::VideoSinkInterface<webrtc::VideoFrame>` の宣言全体
  - コンストラクタ / デストラクタ / `OnFrame` の実装が `src/sora.cpp` に存在しない
  - 実際にインスタンス化する経路もない
- `std::shared_ptr<CapturerSink> capturer_sink_` メンバ
- `~Sora` 内の `capturer_sink_ = nullptr;`
- `webrtc::TaskQueueFactory* task_queue_factory_` メンバ
  - コンストラクタ初期化子にも `= nullptr` 初期化にも入っておらず、参照する箇所も無い
  - git 履歴で確認した限り、2022 年の「Sora C++ SDK 化」で追加されて以降、`src/sora.cpp` / `src/unity.cpp` のどこからも一度も参照されていない
- `src/sora.h` 自身では使っていない include: `#include <media/engine/webrtc_media_engine.h>`
- `#include <thread>` は `src/sora.h` 自身では使っていないが、`src/unity_audio_device.h` が `std::thread` / `std::this_thread` を使用しており、`src/unity_audio_device.h` に `#include <thread>` が無いため `src/sora.h` 経由で供給されている。削除するだけでなく `src/unity_audio_device.h` へ移動する必要がある
- 削除とともに不要になる include: `#include <api/task_queue/task_queue_factory.h>`（`task_queue_factory_` の型定義にのみ使用されている）

`src/converter.cpp` の `#include <sora/vpl_session.h>` も `VplSession` の未使用で残骸となっている。

## 設計方針

- `src/sora.h` から `struct CapturerSink` / `capturer_sink_` / `task_queue_factory_` を削除する
- `src/sora.h` から `<thread>` / `<media/engine/webrtc_media_engine.h>` / `<api/task_queue/task_queue_factory.h>` を削除する
- `src/unity_audio_device.h` に `#include <thread>` を追加する
- `src/sora.cpp` の `~Sora` から `capturer_sink_ = nullptr;` を削除する
- `src/converter.cpp` から `#include <sora/vpl_session.h>` を削除する
- 削除後にビルドが通ることを全ターゲットで確認する
- 挙動変更は無い（そもそも死コード）

## 完了条件

- `src/sora.h` から `struct CapturerSink` / `capturer_sink_` / `task_queue_factory_` が消えている
- `src/sora.h` から削除対象の include 3 件が消えている
- `src/unity_audio_device.h` に `#include <thread>` が追加されている
- `src/sora.cpp` の `~Sora` から `capturer_sink_ = nullptr;` が消えている
- `src/converter.cpp` から `#include <sora/vpl_session.h>` が消えている
- Windows / macOS / iOS / Android / Ubuntu の全ターゲットでビルドが通る
