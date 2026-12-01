# Sora::ProcessAudio の unity_adm_ UAF を修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-process-audio-unity-adm-uaf
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`Sora.ProcessAudio` が Unity のオーディオスレッドなどのメインスレッド以外から呼ばれている最中に `Sora.Dispose()` が実行されると、`sora_process_audio` の `SoraWrapper*` 生ポインタ逆参照と、`~Sora` による `unity_adm_` の nullptr リセットが並行して走り、use-after-free が発生する。`Sora.Dispose()` を呼び出したタイミングと Unity のオーディオコールバックが競合するため、正式リリース前に必ず解消する。

## 現状

C# 側 `SoraUnitySdkExamples/Assets/SoraUnitySdk/Sora.cs` の `Sora.ProcessAudio` は、`src/unity.cpp` の C ABI 関数 `sora_process_audio` を呼ぶ。`sora_process_audio` は `SoraWrapper*` を生ポインタで逆参照して `Sora::ProcessAudio` を呼び出す:

```cpp
void sora_process_audio(void* p, const void* buf, int offset, int samples) {
  auto wsora = (SoraWrapper*)p;
  wsora->sora->ProcessAudio(buf, offset, samples);
}
```

`src/sora.cpp` の `Sora::ProcessAudio` は次のように `unity_adm_` を触る:

```cpp
void Sora::ProcessAudio(const void* p, int offset, int samples) {
  if (!unity_adm_) {
    return;
  }
  // 今のところステレオデータを渡すようにしてるので2倍する
  unity_adm_->ProcessAudioData((const float*)p + offset, samples * 2);
}
```

`unity_adm_` は `webrtc::scoped_refptr<UnityAudioDevice>` のメンバで、`~Sora` の中で以下のように nullptr 代入されて破棄される:

```cpp
capturer_sink_ = nullptr;
capturer_ = nullptr;
unity_adm_ = nullptr;
```

`Sora.Dispose()` は `sora_destroy` を呼び `SoraWrapper` を delete する。`SoraWrapper` が保持する `std::shared_ptr<Sora>` の最後の参照が落ちると `~Sora` が走り、上記の `unity_adm_ = nullptr` が実行される。

`Sora.ProcessAudio` はサンプル (SoraSample.cs の Render コルーチン) ではメインスレッドから呼ばれるが、`OnAudioFilterRead` のような Unity のオーディオコールバックから呼ぶとメインスレッドとは別のスレッド (オーディオスレッド) から実行される。`sora_process_audio` の `SoraWrapper*` 逆参照と `unity_adm_` の読み書きには、`Sora.Dispose()` 側の `delete SoraWrapper` / `~Sora` に対する同期が一切ない。

このため `Sora.Dispose()` の実行中に別スレッドの `Sora.ProcessAudio` が走ると、破棄済みの `SoraWrapper` または `Sora` を逆参照し、あるいは破棄済みの `UnityAudioDevice` を触って SEGV する。

## 設計方針

- `sora_process_audio` が `SoraWrapper*` を生ポインタで逆参照しているのが UAF の入口であるため、これを解消する
  - 0014 が `Sora::RenderCallbackStatic` に対して進めている方式 (IdPointer の weak_ptr 化と、呼び出し中 `std::shared_ptr<Sora>` を保持する設計) に揃える
  - IdPointer の weak_ptr 化は 0014 の範囲であり、本 issue は 0014 が解決済みであることを前提とする
  - `sora_process_audio` の引数を `void* p` から `ptrid_t id` に変更し、`src/unity.h` の宣言と `src/unity.cpp` の実装を追随させる
    - 0014 が導入した Sora 用の IdPointer のルックアップで `std::shared_ptr<Sora>` を取得し、取得できなければ何もせず return する
    - 取得できた場合は `Sora::ProcessAudio` の実行中その `std::shared_ptr<Sora>` を保持し続ける。これにより `sora_destroy` と並行しても `~Sora` は走らず、`unity_adm_` を含むメンバへのアクセスは安全になる
  - C# 側 `Sora.ProcessAudio` は `p` を参照しない
    - `Sora()` コンストラクタで `sora_get_render_callback_event_id(p)` を呼び、返った Sora の ID をフィールドに保持する
    - `ProcessAudio` は保持した ID を `sora_process_audio` に渡す。`Dispose()` で `p = IntPtr.Zero` にした後も ID は使え、IdPointer のルックアップが失敗した場合は何もせず return する
    - 呼び出しのたびに `sora_get_render_callback_event_id(p)` を呼ぶと `p` の逆参照が残るため、ID はコンストラクタで一度だけ取得して保持する
  - `sora_process_audio` は `SoraWrapper*` を受け取らなくなるため、0012 の null チェック対象から外れる。`buf` / `offset` / `samples` の検証は 0048 の範囲であり、本 issue では扱わない
- `unity_adm_` は Connect の実行中に設定され、Connect の実行中以外は `~Sora` まで再設定されず、`~Sora` でのみ nullptr にされる
  - `ProcessAudio` と `~Sora` の競合に対しては、上記の寿命保証により原理的に消えるため、`unity_adm_` 自体の atomic 化は不要
  - `ProcessAudio` が保持した `std::shared_ptr<Sora>` が最後の参照になる場合、`~Sora` はオーディオスレッド上で走る。`~Sora` は `renderer_.reset()` や `io_thread_->Stop()` などを行うためオーディオスレッドをブロックし得るが、UAF は発生しない
  - 寿命保証と独立に `unity_adm_` を守る方針を採る場合のみ、C++20 の `std::atomic<std::shared_ptr<UnityAudioDevice>>` または `std::mutex` を検討する。ただし `UnityAudioDevice` は webrtc の `scoped_refptr` で管理されているため、shared_ptr 化する場合は webrtc の参照カウントとの整合が必要
- `Sora.cs` の `Dispose()` の順序変更 (adapter の破棄を先に行う等) は 0016 の範囲であり、本 issue では扱わない
- オーディオの破棄 race を扱う 0016 (AudioTransportImpl の audio_sink_ UAF) と 0017 (UnityAudioDevice の device_buffer_ race) とは対象が異なるが、Sora の寿命管理の方針は揃える

## 完了条件

- `Sora.ProcessAudio` の呼び出し経路 (C# の `Sora.ProcessAudio` から `sora_process_audio` まで) が破棄済みの `SoraWrapper` / `Sora` を逆参照しないことを設計レベルで保証する
  - C# 側はコンストラクタで取得した ID だけを使い、`ProcessAudio` の呼び出し時に `p` を参照しない
- `Sora::ProcessAudio` と `~Sora` の並行実行で UAF が発生しないことを設計レベルで保証する
- 別スレッドから `Sora.ProcessAudio` を呼び出している最中に `Sora.Dispose()` を実行しても SEGV しないことを確認する
  - この検証は 0017 (device_buffer_ race) が解決済みであることを前提とする。解決前は UnityAudioDevice 内部の race 経由で SEGV し得るため、単独で検証する場合は Sora の寿命と `unity_adm_` へのアクセスに範囲を限定する
- `Sora.Dispose()` の後に `Sora.ProcessAudio` を呼んでも SEGV しないことを確認する
  - 保持した ID のルックアップが失敗した場合は何もせず return する
- `Sora.Dispose()` と `Sora.ProcessAudio` を頻繁に繰り返すソークテストで SEGV せず、RSS が安定していることを確認する
- `CHANGES.md` の `## develop` に `[FIX] Sora::ProcessAudio の unity_adm_ UAF を修正する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
