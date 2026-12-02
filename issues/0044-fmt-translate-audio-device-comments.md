# unity_audio_device.h と unity_camera_capturer_d3d12.cpp の英語コメントを日本語に翻訳する

- Priority: High
- Created: 2026-08-27
- Branch: fmt/translate-audio-device-comments
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`src/unity_audio_device.h` に残っている 19 箇所の英語コメントのうち、説明コメント 18 箇所を日本語に翻訳し、識別子のみの `//webrtc::AudioDeviceModule` を `// webrtc::AudioDeviceModule` に整形する。あわせて `src/unity_camera_capturer_d3d12.cpp` 先頭の英語コメントを日本語に翻訳する。AGENTS.md の「コメントは全て日本語にすること」規約に沿った状態に揃える。

## 現状

`src/unity_audio_device.h` の `UnityAudioDevice` は webrtc `AudioDeviceModule` を override する形で書かれており、interface のメソッド群ごとに置かれたセクションヘッダコメントが英語のまま残っている。対象は次の 19 箇所で、18 箇所が説明コメント、`//webrtc::AudioDeviceModule` は識別子のみのラベルである:

- `//opus supports up to 48khz sample rate, enforce 48khz here for quality`（コメント記号の直後にスペースが無いスタイル違反も併存）
- `//webrtc::AudioDeviceModule`
- `// Retrieve the currently utilized audio layer`
- `// Full-duplex transportation of PCM audio`
- `// Main initialization and termination`
- `// Device enumeration`
- `// Device selection`
- `// Audio transport initialization`
- `// Audio transport control`
- `// Audio mixer initialization`
- `// Speaker volume controls`
- `// Microphone volume controls`
- `// Speaker mute control`
- `// Microphone mute control`
- `// Stereo support`
- `// Playout delay`
- `// Only supported on Android.`
- `// Enables the built-in audio effects. Only supported on Android.`
- `// Only supported on iOS.`

さらに `src/unity_camera_capturer_d3d12.cpp` の先頭には `// D3D12 implementation of UnityCameraCapturer similar to D3D11 version` という英語コメントが残っている。

## 設計方針

- `src/unity_audio_device.h` の英語の説明コメント 18 箇所（webrtc の interface のメソッド群ごとのセクションヘッダと、`ProcessAudioData` 内の 48kHz 制約を説明するコメントなど）をすべて日本語に翻訳する
- `//webrtc::AudioDeviceModule` は識別子のみのラベルなので原語のまま残し、コメント記号の直後にスペースを入れて `// webrtc::AudioDeviceModule` に整形する。日本語の補足を添えてもよい
- コメントアウトされたデバッグログ（`//RTC_LOG(...)` など）と旧実装メモ（`//*audioLayer = ...` など）の削除は `issues/0063-fmt-remove-audio-device-commented-logs.md` のスコープであり、本 issue では翻訳しない
- ファイル先頭の include 群ラベル `// webrtc` と、末尾の `#endif  // WEBRTC_IOS` / `}  // namespace sora_unity_sdk` は識別子・プリプロセッサラベルのみなので翻訳対象外とする
- 翻訳対象のコメントはコメント記号の直後にスペースを入れるスタイルに揃える
- 訳文は原文の意味を保ちつつ日本語として自然な表現にする
- 単純翻訳が難しい webrtc 用語（例: AudioTransport / mixer initialization）はカタカナや原語のまま残し、意味を補足する
- 挙動変更は無い

## 完了条件

- `src/unity_audio_device.h` の英語の説明コメント 18 箇所がすべて日本語に置き換わっている（コメントアウトされたデバッグログ・旧実装メモの削除は `issues/0063-fmt-remove-audio-device-commented-logs.md` の対象）
- `//webrtc::AudioDeviceModule` にコメント記号直後のスペースが入っている
- `src/unity_camera_capturer_d3d12.cpp` 先頭のコメントが日本語である
- 対象 2 ファイルに、AGENTS.md の「コメントは全て日本語にすること」に反する説明コメントが残っていない（`// webrtc` などのラベルと、コメントアウトされたデバッグログ・旧実装メモは除く）
- 全ターゲットでビルドが通る
