# AudioTransportImpl の audio_sink_ 生ポインタ保持による UAF を修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-audio-transport-sink-uaf
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`AudioTransportImpl::audio_sink_` が `webrtc::AudioTrackSinkInterface*` の生ポインタで sink を保持しており、オーディオスレッド (Unity 音声入力時は Unity のオーディオスレッド、デバイス録音時は ADM の録音スレッド) が `RecordedDataIsAvailable` で叩いている最中に C# 側の `AudioTrackSinkAdapter.Dispose` が走ると use-after-free になる。併せて `Sora.cs` の `Dispose()` が `sora_destroy → adapter.Dispose` の順序になっている問題も解消する。sink 差し替えの操作で踏みうる致命的な UAF。

## 現状

`src/unity_audio_device.h` の `AudioTransportImpl` は次のように `audio_sink_` を生ポインタで保持している:

```cpp
struct AudioTransportImpl : public webrtc::AudioTransport {
  AudioTransportImpl(webrtc::AudioTrackSinkInterface* audio_sink)
      : audio_sink_(audio_sink) {}
  ...
  int32_t RecordedDataIsAvailable(...) override {
    if (audio_sink_ != nullptr) {
      audio_sink_->OnData(audioSamples, nBytesPerSample * 8, samplesPerSec,
                          nChannels, nSamples, std::nullopt);
    }
    ...
  }

 private:
  webrtc::AudioTransport* audio_transport_ = nullptr;
  webrtc::AudioTrackSinkInterface* audio_sink_ = nullptr;
};
```

C# 側 `SoraUnitySdkExamples/Assets/SoraUnitySdk/Sora.cs` の `SenderAudioTrackSink` setter は、null を代入した場合に次の流れで sink を差し替える:

```csharp
if (this.senderAudioTrackSinkAdapter != null)
{
    sora_set_sender_audio_track_sink(this.p, IntPtr.Zero);
    this.senderAudioTrackSinkAdapter.Dispose();  // 内部で sora_audio_track_sink_destroy → AudioTrackSinkImpl を delete
    this.senderAudioTrackSinkAdapter = null;
    this.senderAudioTrackSink = null;
}
```

null 以外を代入した場合は新しい `AudioTrackSinkAdapter` を作って `sora_set_sender_audio_track_sink` に渡すだけで、旧 `senderAudioTrackSinkAdapter` の `Dispose` を呼ばない。

しかしネイティブ側の `AudioTransportImpl::audio_sink_` は `Sora::CreateADM` で作られた時点の `sender_audio_track_sink_` を生ポインタとしてコピー保持しているだけで、C# 側の destroy との同期はない。`RecordedDataIsAvailable` は Unity 音声入力時は Unity のオーディオスレッドから、デバイス録音時は ADM の録音スレッドから呼ばれ続けており、`audio_sink_` が指す `AudioTrackSinkImpl` が delete されると次の `OnData` 呼び出しで UAF になる。

さらに、null 以外の差し替えでは `sora_set_sender_audio_track_sink` が `Sora::sender_audio_track_sink_` を更新するだけで `AudioTransportImpl::audio_sink_` は `Sora::CreateADM` で作られた時点の値のままなので、差し替え後の sink にはデータが届かず、旧 sink が呼ばれ続ける。

さらに C# 側 `Sora.cs` の `Dispose()` は次の順序で処理する:

```csharp
sora_destroy(p);
p = IntPtr.Zero;
...
foreach (var adapter in audioTrackSinks.Values) adapter.Dispose();
if (senderAudioTrackSinkAdapter != null) senderAudioTrackSinkAdapter.Dispose();
```

`sora_destroy` は SoraWrapper を delete するが、内部の `std::shared_ptr<Sora>` が最後の参照でなければ `~Sora` は動かない。`GetStats` などで shared_from_this() した参照が残っていれば、`sora_destroy` 後も生きている `Sora` の `AudioTransportImpl::audio_sink_` が dangling 参照になる。

## 設計方針

- `AudioTransportImpl::audio_sink_` を `std::shared_ptr<webrtc::AudioTrackSinkInterface>` に変更する
  - `webrtc::AudioTrackSinkInterface` は refcounted ではないため `webrtc::scoped_refptr` では保持できない
  - 実体は `AudioTrackSinkImpl` だが、`AudioTrackSinkImpl` は `src/unity.cpp` 内で定義されており `src/unity_audio_device.h` から参照できないため、型消去した `std::shared_ptr<webrtc::AudioTrackSinkInterface>` で保持する
  - `std::shared_ptr` は必ず `AudioTrackSinkImpl*` から生成する (`webrtc::AudioTrackSinkInterface` のデストラクタは protected のため、`webrtc::AudioTrackSinkInterface*` からの `delete` はできない。現行の `sora_audio_track_sink_destroy` も `AudioTrackSinkImpl*` にキャストして `delete` している)
- `audio_sink_` は `std::atomic<std::shared_ptr<webrtc::AudioTrackSinkInterface>>` で保持し、`RecordedDataIsAvailable` は `load()` でローカルにコピーしてから `OnData` を呼ぶ
  - 差し替えは `store()` で行う。コピーした `shared_ptr` は `OnData` の完了まで sink を生かすため、`RecordedDataIsAvailable` の実行中に差し替えが起きても UAF にならない
  - 0017 (`UnityAudioDevice` の `device_buffer_` race) の `std::atomic<std::shared_ptr<...>>` 方式と揃える
- C# 側からネイティブ側へ sink を渡す経路を、`AudioTrackSinkImpl` の所有権を持つハンドルに変更する
  - `src/unity.cpp` の `sora_audio_track_sink_create` は `std::shared_ptr<AudioTrackSinkImpl>` を保持するハンドル (例: `struct AudioTrackSinkHandle`) を返す
  - `sora_audio_track_sink_destroy` はハンドルを破棄して `shared_ptr` の参照カウントを減らすだけで、`AudioTrackSinkImpl` を直接 `delete` しない
  - `sora_audio_track_add_sink` / `sora_audio_track_remove_sink` はハンドルから `AudioTrackSinkImpl*` を取り出して `AddSink` / `RemoveSink` に渡す
  - `sora_set_sender_audio_track_sink` はハンドルから `std::shared_ptr<webrtc::AudioTrackSinkInterface>` を取り出して `Sora::SetSenderAudioTrackSink` に渡す
  - ハンドルは `void*` のまま C# 側に渡すため、C# 側の `AudioTrackSinkAdapter.Ptr` の扱いは変えない
- `AudioTrackSinkImpl` の最終破棄時に C# 側の後始末を行う解放コールバックを追加する
  - `src/unity.h` に `audio_track_sink_release_cb_t` を追加し、`sora_audio_track_sink_create` の引数に加える
  - `~AudioTrackSinkImpl` から解放コールバックを `userdata` 付きで呼ぶ
  - C# 側 `AudioTrackSinkAdapter` は `Dispose` で `sora_audio_track_sink_destroy` により参照カウントを減らし、`GCHandle.Free` と thunk delegate の解放は解放コールバックで行う
  - 理由: `AudioTransportImpl` が参照を保持している間はネイティブ sink が `OnData` を呼ばれ得るため、`Dispose` の時点で `GCHandle` を解放すると、オーディオスレッドの `OnDataThunk` が `GCHandle.FromIntPtr(userdata).Target` で解放済みハンドルを触って例外になる。thunk delegate も adapter が保持しているため、adapter が GC されるとネイティブ側の関数ポインタが不正になる
- `Sora::SetSenderAudioTrackSink` を `std::shared_ptr<webrtc::AudioTrackSinkInterface>` を受け取る形に変更し、`sender_audio_track_sink_` の型も揃える
  - Connect 前は `sender_audio_track_sink_` の更新だけを行い、Connect 時の `CreateADM` で `UnityAudioDevice` に渡す
  - Connect 後は `unity_adm_->SetAudioSink(...)` で `AudioTransportImpl` の `audio_sink_` も差し替える (`unity_adm_` が null の場合は `sender_audio_track_sink_` の更新だけ)
  - `Sora::CreateADM` と `UnityAudioDevice` のコンストラクタ / `Create` の `audio_sink` 引数も `std::shared_ptr<webrtc::AudioTrackSinkInterface>` に変更する
- C# 側 `SenderAudioTrackSink` setter を次のように変更する
  - null 以外を代入した場合、新しい adapter を設定した後に旧 `senderAudioTrackSinkAdapter` を `Dispose` する
  - null を代入した場合は既存どおり `sora_set_sender_audio_track_sink(this.p, IntPtr.Zero)` でネイティブ側を先に外してから adapter を `Dispose` する
  - docstring の「Connect() 後に値を書き換えた場合の挙動は未定義動作」を、Connect 後の差し替えが安全に行える旨に更新する
- C# 側 `Sora.cs` `Dispose()` の順序を「adapter の破棄 → `sora_destroy(p)`」に変更する
  - すべての sink を先に解放してから Sora 本体を destroy する
  - `audioTrackSinks` に登録した受信側 sink は `webrtc::AudioTrackInterface::AddSink` が生ポインタで保持しており、上記の参照カウントでは保護されない。`AudioTrackSinkAdapter` に登録先トラックの `IntPtr` を持たせ、`Dispose()` で `sora_audio_track_remove_sink` を呼んでトラックから外してからハンドルを破棄する
    - `AudioTrack.RemoveSink` で先に外している場合は二重に外すだけで no-op になる
    - トラックの `IntPtr` は `AudioTrack.RemoveSink` と同じく、トラックが生存している間に使う前提とする。`OnRemoveMediaStreamTrack` の時点で `RemoveSink` を呼ぶ既存の使い方では `Sora.Dispose()` の時点で `audioTrackSinks` は空になる
- `sora_audio_track_sink_destroy` と C# 側 `AudioTrackSinkAdapter.Dispose` の責務分担を明確にする
  - GCHandle と thunk delegate は C# 側が解放し、ネイティブ側は参照カウントの増減のみを行う (解放コールバックで C# 側へ最終破棄を通知する)
- 別 issue で扱う `UnityAudioDevice::ProcessAudioData` の thread race (0017) と方針を揃える

## 完了条件

- `AudioTransportImpl` の sink 保持が生ポインタから `std::atomic<std::shared_ptr<webrtc::AudioTrackSinkInterface>>` ベースに変更されている
- sink の差し替え・null 代入が `AudioTransportImpl` の保持する参照に反映され、差し替え後に新しい sink が `OnData` を受け取る
- `RecordedDataIsAvailable` の実行中に C# 側で sink を差し替えても UAF が発生しないことを確認する
- `AudioTrackSinkImpl` の最終破棄時に解放コールバックが呼ばれ、その時点で C# 側の `GCHandle` と thunk delegate が解放される
- `SenderAudioTrackSink` setter で null を代入するテストシナリオで SEGV しないことを確認する
- `SenderAudioTrackSink` setter で sink を差し替えるテストシナリオで、旧 sink が解放され、新しい sink にデータが届くことを確認する
- C# 側 `Sora.cs` `Dispose()` の順序が「アダプタ破棄 → sora_destroy」に変更され、`audioTrackSinks` の各 adapter はトラックから `sora_audio_track_remove_sink` で外してから破棄されている
- `SenderAudioTrackSink` setter の docstring が更新され、「Connect() 後の差し替え」が安全に行える旨になっている
- `CHANGES.md` の `## develop` に `[FIX] AudioTransportImpl の audio_sink_ UAF を修正する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
