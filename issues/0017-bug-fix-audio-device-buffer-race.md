# UnityAudioDevice の device_buffer_ / initialized_ の thread race を修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-audio-device-buffer-race
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`UnityAudioDevice::ProcessAudioData` が Unity スレッドから `device_buffer_->SetRecordedBuffer` を叩いている最中に、worker thread から `Terminate()` が並行して呼ばれると `device_buffer_.reset()` が完了して nullptr デリファレンスによる SEGV になる。`initialized_` / `is_recording_` は `std::atomic<bool>` だが、フラグ評価と `device_buffer_` の使用は別々の操作であり、評価を通過した直後に `Terminate()` が `device_buffer_.reset()` を実行すると後続の使用が破棄済みメモリを触る。フラグの atomicity だけでは防げないため、正式リリース前に必ず対応する。

## 現状

`src/unity_audio_device.h` の `UnityAudioDevice::ProcessAudioData` は次のように動作する:

```cpp
void ProcessAudioData(const float* data, int32_t size) {
  if (!adm_recording_ && initialized_ && is_recording_) {
    for (int i = 0; i < size; i++) {
      converted_audio_data_.push_back(...);
    }
    int chunk_size = 48000 * 2 / 100;
    while (converted_audio_data_.size() > chunk_size) {
      device_buffer_->SetRecordedBuffer(converted_audio_data_.data(),
                                        chunk_size / 2);
      device_buffer_->DeliverRecordedData();
      ...
    }
  }
}
```

`Terminate()` は次のように動作する:

```cpp
virtual int32_t Terminate() override {
  DoStopPlayout();
  initialized_ = false;
  is_recording_ = false;
  is_playing_ = false;
  device_buffer_.reset();
  ...
}
```

`initialized_` / `is_recording_` / `is_playing_` は `std::atomic<bool>` だが、`device_buffer_` は `std::unique_ptr<webrtc::AudioDeviceBuffer>` であり、`ProcessAudioData` の「フラグ評価」と「`device_buffer_` の使用」は別々の操作として行われる。

Unity スレッドの `ProcessAudioData` が `initialized_ && is_recording_` を true と評価した直後、worker thread の `Terminate()` が `initialized_ = false` と `device_buffer_.reset()` を実行して完走すると、`ProcessAudioData` の後続で `device_buffer_->SetRecordedBuffer(...)` を呼ぶ瞬間には既に破棄済みメモリを触ることになる。フラグが atomic でも、評価と使用の間に明示的な同期がないためこの race は防げない。

`Terminate()` は libwebrtc の worker thread からも呼ばれる。`src/sora.cpp` の `Sora::CreateADM` は `configure_dependencies` で `dependencies.adm` に `unity_adm_` を設定しており、libwebrtc の voice engine は ADM の `Terminate()` を worker thread 上で呼ぶ。`~UnityAudioDevice()` も `Terminate()` を呼ぶ。

`device_buffer_.reset()` は `device_buffer_` を nullptr にするため、フラグ評価を通過した `ProcessAudioData` は破棄済みメモリだけでなく nullptr を掴むこともある。

## 設計方針

- `device_buffer_` を `std::atomic<std::shared_ptr<webrtc::AudioDeviceBuffer>>` に変更し、`ProcessAudioData` は `load()` でローカルにコピーしてから触る
  - プロジェクトは C++20 (`CMakeLists.txt` の `CXX_STANDARD 20`) であり、Windows は MSVC、Windows 以外は libwebrtc 同梱の libc++ を include してビルドするため `std::atomic<std::shared_ptr<T>>` を利用できる
  - 単なる `std::shared_ptr` の並行 read / write は data race (UB) になるため、非 atomic の `std::shared_ptr` にはしない
  - `device_buffer_` の全使用箇所 (`Init` の生成、`HandleAudioData` の `RequestPlayoutData` / `GetPlayoutData`、`InitPlayout` / `InitRecording`、`RegisterAudioCallback`、`Terminate` の破棄) を atomic アクセスに追随させる
    - `Init` は `std::make_shared` で生成して `store()` する
    - `Terminate` の `device_buffer_.reset()` は `store(nullptr)` に置き換える
- `ProcessAudioData` は `load()` したローカルコピーが nullptr なら何もせず return する
  - `Terminate()` はフラグを false にした後に `device_buffer_` を空にするため、フラグ評価を通過した直後の `load()` は nullptr を取り得る。参照カウントによる寿命保証だけでは nullptr デリファレンスは防げない
- `HandleAudioData` は `DoStopPlayout()` の join が完了してから `Terminate()` が `device_buffer_` を空にするため、ループ中に nullptr を掴まない
  - `Terminate()` は `DoStopPlayout()` でプラウトスレッドを join してから `device_buffer_` を破棄する既存の順序を維持する
- 方式は `std::atomic<std::shared_ptr<...>>` を採用する
  - 0016 (AudioTransportImpl の audio_sink_ UAF) が本 issue の `std::atomic<std::shared_ptr<...>>` 方式に揃えるとしており、両 issue で同じ方式を使う
  - `std::atomic<std::shared_ptr<T>>` を対象プラットフォームの標準ライブラリが提供しない場合に限り、mutex で `ProcessAudioData` と `Terminate` を直列化する方式へ切り替える
- `initialized_` / `is_recording_` / `is_playing_` は既に `std::atomic<bool>` であり、変更しない
  - 「フラグを先に false にする」だけでは既にフラグ評価を通過した `ProcessAudioData` を止められないため、フラグ操作では保護しない
- 0015 (`Sora::ProcessAudio` の `unity_adm_` UAF) と方針を揃える
  - 0015 の寿命保証が入ると `Sora.Dispose()` の経路では `~Sora` が `Sora.ProcessAudio` と重ならなくなるが、`UnityAudioDevice` は libwebrtc の ADM として worker thread から `Terminate()` を呼ばれるため、内部の不変条件として `device_buffer_` の寿命を守る
- 同じ teardown window で `AudioTransportImpl::audio_transport_` も nullptr になり得るが、その nullptr 競合の解消は本 issue の範囲外とする

## 完了条件

- `device_buffer_` が `std::atomic<std::shared_ptr<webrtc::AudioDeviceBuffer>>` で保持され、`ProcessAudioData` が `load()` したローカルコピーを nullptr チェックしてから `SetRecordedBuffer` / `DeliverRecordedData` を呼ぶ
- `ProcessAudioData` と `Terminate` の並行実行で、`device_buffer_` の破棄に起因する SEGV が発生しないことを設計レベルで保証する
  - ローカルコピーが nullptr の場合は `ProcessAudioData` が何もせず return する
  - ローカルコピーが非 nullptr の場合は参照カウントにより `SetRecordedBuffer` / `DeliverRecordedData` の実行中に `webrtc::AudioDeviceBuffer` が破棄されない
- 別スレッドから `Sora.ProcessAudio` を呼び出し続けている最中に `Sora.Dispose()` を実行するシナリオで、`device_buffer_` の破棄に起因する nullptr デリファレンスが発生しないことを確認する
  - 0015 の修正が入ると `Sora.Dispose()` の経路では `~Sora` が `Sora.ProcessAudio` と重ならなくなるため、本 race は再現しにくくなる。0015 未実装の状態で確認するか、`ProcessAudioData` と `Terminate` を直接並行実行して確認する
- 全プラットフォームでビルドが通ること (`std::atomic<std::shared_ptr<T>>` の利用可否を含む)
- `CHANGES.md` の `## develop` に `[FIX] UnityAudioDevice の device_buffer_ thread race を修正する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
