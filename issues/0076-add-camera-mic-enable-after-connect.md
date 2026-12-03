# カメラ/マイクを掴まずに接続してあとから有効化できるようにする

- Created: 2026-09-10
- Completed: {YYYY-MM-DD}
- Branch: feature/add-camera-mic-enable-after-connect
- Polished: 2026-12-03
- Reporter: @torikizi

## 目的

音声・映像を有効にしたシグナリング (audio:true, video:true) で接続しつつ、開始時はカメラやマイクのデバイスを掴まず送信も行わず、接続を維持したままユーザーの操作であとから有効化できるようにする。会議アプリなどで入室時にカメラ・マイクをオフにしておき、必要になった時点でオンにするユースケースに対応するため。

## 現状

- `Sora.Config` には `NoVideoDevice` / `NoAudioDevice` があり、接続時にデバイスを掴まないようにできる。`NoAudioDevice` を true にするとダミーの ADM が使われる (`Sora::CreateADM`)。ただし iOS では `Sora::Connect` が `role` が `sendonly` / `sendrecv` かつ `UnityAudioInput = false` の場合に `IosAudioInit` (`AVAudioSession` の入力初期化) を必ず呼ぶため、`NoAudioDevice = true` でも入力デバイスの初期化が走る。
- iOS の ADM は音声再生と録音で同一の full-duplex オーディオユニットを使う。`AudioDeviceIOS::InitPlayout` は `InitPlayOrRecord` を呼び、音声再生を開始すると入力デバイスも初期化される。`StopRecording` は音声再生中のオーディオユニットを停止しないため、マイクを掴まない状態を保つには録音だけでなく音声再生の初期化も考慮する必要がある。
- 実行時のミュートは `Sora.AudioEnabled` / `Sora.VideoEnabled` として実装済み。これは `AudioTrackInterface::set_enabled` / `VideoTrackInterface::set_enabled` を切り替えて送信を止めるソフトウェアミュートであり、デバイスは掴んだままになる。
- 接続後のカメラ切り替えは `Sora.SwitchCamera` がある。`SwitchCamera` の remarks は `NoVideoDevice = false` で接続した場合を想定しており、`NoVideoDevice = true` で接続した場合の動作は保証されていない。`Sora::DoSwitchCamera` には `video_track_` が null の場合に `AddTrack` する分岐がある。
- マイクは接続後にデバイスを有効化・無効化する API が無い。`UnityAudioDevice` の `MicrophoneMuteIsAvailable` / `SetMicrophoneMute` は ADM に対するハードウェアミュートであり、デバイスを掴む・解放する操作ではなく、`Sora` クラスおよび C# 側には公開されていない。
- ハードウェアミュートの API は iOS SDK (`setVideoHardMute` など) と Android SDK (`setAudioHardMute` など) では提供されており、本 SDK では未対応である。

## 設計方針

- 接続時にデバイスを掴まず、接続後にカメラ・マイクを掴んで有効化する API を追加する。新フラグを指定しない場合の既存の `NoVideoDevice` / `NoAudioDevice` の挙動は変えず、新たな `Sora.Config` のフラグ (カメラ用とマイク用) でこのモードを有効にする。フラグ名と、`NoVideoDevice` / `NoAudioDevice` との同時指定時の扱い (排他または新フラグ優先) は実装時に決める。
- シグナリングは audio:true, video:true を維持し、デバイスを掴んでいない間は送信しない。現在の実装では音声トラックは `DoConnect` (`src/sora.cpp`) の送信 role (`sendonly` / `sendrecv`) で必ず作成され `OnSetOffer` で追加されるため、`NoAudioDevice = true` だけでは送信は止まらない。新モードでは音声トラックと映像トラックを接続時に追加し、開始時は `AudioEnabled = false` / `VideoEnabled = false` にして送信を止める。
- 有効化・無効化は接続を維持したまま行えるようにし、無効化時は録音・キャプチャを停止して送信を止める。デバイスの物理的な解放はプラットフォームの制約に従う。iOS で音声再生を継続する場合、ADM の full-duplex オーディオユニットが残るため、マイクは録音停止までとなる。
- 映像は、接続時にダミーの映像トラック (黒フレームを生成するソース) を `OnSetOffer` で追加して送信方向の映像 m-line を確立し、開始時は `VideoEnabled = false` にしておく。有効化は `Sora::DoSwitchCamera` の `ReplaceTrack` 経路で既存の sender に実トラックを差し替える。接続後の `AddTrack` は既存の SDP の方向を変えるだけで再交渉なしには送信されないため、`video_track_` が null の `AddTrack` 経路は新モードでは使わない。
- マイクは ADM ごと差し替えず、実 ADM の録音制御 (`StartRecording` / `StopRecording` など) で有効化・無効化する。`NoAudioDevice = true` のダミー ADM は `StartRecording` / `StopRecording` が実デバイスを操作しないため、新モードでは実 ADM を生成し、`UnityAudioDevice` で WebRTC からの録音開始要求を有効化まで保留する。iOS では新モード時に `Sora::Connect` の `IosAudioInit` を呼ばず、録音の初期化を有効化まで遅らせる。ADM は `SoraClientContext` の生成時に固定されるため、接続中の差し替えはできない。必要であれば Sora C++ SDK 側の対応も検討する。
- ソフトウェアミュート (`Sora.AudioEnabled` / `Sora.VideoEnabled`) は送信停止のみでデバイスを掴み続けるのに対し、本機能はデバイスの掴み・解放を行う、という役割分担を整理する。iOS で音声再生を継続する場合のマイクの扱いも含めて、ドキュメントに明記する。

## 完了条件

- audio:true, video:true のシグナリングで、カメラ・マイクのデバイスを掴まずに接続でき、デバイスを掴んでいない間は音声・映像の送信を行わない。ただし iOS で音声再生を開始する場合、ADM の full-duplex オーディオユニットにより入力デバイスが初期化されるため、マイクは録音停止までとなる。
- 新フラグを指定しない場合の既存の `NoVideoDevice` / `NoAudioDevice` の挙動が変わらない。
- 接続を維持したまま、あとからカメラ・マイクを有効化できる。
- 有効化したあとで再度無効化し、録音・キャプチャを停止して送信を止められる。カメラはデバイスを解放でき、マイクはプラットフォームの制約に従って解放される (iOS で音声再生を継続する場合は full-duplex のオーディオユニットが残る)。
- サンプルでこの一連の操作を確認できる。
- 新しい API と iOS で音声再生を継続する場合のマイクの制約を `sora-unity-sdk-doc` に追記する。
