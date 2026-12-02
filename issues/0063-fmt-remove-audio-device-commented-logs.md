# src/unity_audio_device.h のコメントアウトされたデバッグログと旧実装メモを削除する

- Priority: Low
- Created: 2026-08-27
- Branch: fmt/remove-audio-device-commented-logs
- Polished: 2026-12-03

## 目的

`src/unity_audio_device.h` に残っている `//RTC_LOG(...)` などのデバッグログのコメントアウトと、`//*audioLayer = ...` `//*available = true;` の実装削除メモを掃除する。これらは 2019 年に追加されて以降、無効化したまま長期間放置されており、AGENTS.md の「Don't live with broken windows」に反する状態になっている。

## 現状

`src/unity_audio_device.h` には残骸が次の 4 箇所ある。

- `AudioTransportImpl::RecordedDataIsAvailable` の `audio_sink_ != nullptr` 分岐先頭にある `// RTC_LOG(LS_INFO)` から始まるデバッグログのコメントアウト 4 行
- `HandleAudioData` 内の `//RTC_LOG(LS_INFO) << "handle audio data: chunk_size=" ...` のコメントアウト 2 行
- `ActiveAudioLayer` 内の `//*audioLayer = AudioDeviceModule::kPlatformDefaultAudio;`
- `StereoPlayoutIsAvailable` 内の `//*available = true;`

これら以外にこのファイルには有効な `RTC_LOG(LS_INFO) << ...` 呼び出しが多数あるが、これらは意図的に残しているログであり削除対象ではない。デバッグログとして残す意図があるなら本来はマクロ制御で残すべきだが、単純なコメントアウトのままで温存されており、broken windows に該当する。

## 設計方針

- `src/unity_audio_device.h` から `//RTC_LOG(` と `// RTC_LOG(` のコメントアウトを全て削除する（現状で該当するのは `AudioTransportImpl::RecordedDataIsAvailable` の 4 行と `HandleAudioData` の 2 行のみ）
- `//*audioLayer = ...` と `//*available = true;` の旧実装メモ 2 行を削除する
- `StereoPlayoutIsAvailable` の `// 今はステレオには対応しない` は現行実装の説明コメントであり、`//*available = true;` とは別物なので残す
- 現時点で有効な `RTC_LOG` 呼び出しは残す
- 上記 4 箇所以外のコメントには触れない
- 英語コメントの日本語化は `issues/0044-fmt-translate-audio-device-comments.md` で扱うため、本 issue では翻訳しない
- 挙動変更は無い

## 完了条件

- `src/unity_audio_device.h` から `//RTC_LOG(` と `// RTC_LOG(` のコメントアウトが消えている
- 旧実装メモ（`//*audioLayer` と `//*available`）が消えている
- `StereoPlayoutIsAvailable` の `// 今はステレオには対応しない` が残っている
- 有効な `RTC_LOG` 呼び出しに変更が無い
- Windows / macOS / iOS / Android / Ubuntu のビルドが通り、オーディオ機能に回帰が無い
