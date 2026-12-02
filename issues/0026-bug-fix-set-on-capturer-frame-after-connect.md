# SetOnCapturerFrame が Connect 後の null 化で NRE を起こす問題を修正する

- Priority: High
- Created: 2026-08-27
- Branch: feature/fix-set-on-capturer-frame-after-connect
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`Sora::DoConnect` は `on_capturer_frame_` の std::function を on_frame ラムダに**値キャプチャ**しているため、Connect 後に C# 側で `Sora.OnCapturerFrame = null` を設定しても (native の `SetOnCapturerFrame(nullptr)` に相当)、キャプチャラ内部の callback は解除されず、Managed 側の `onCapturerFrame` が null になった状態で native からコールバックが飛ぶと `sora!.onCapturerFrame!(frame)` で NullReferenceException になる。

## 現状

`src/sora.cpp` の `Sora::DoConnect` は次のように on_frame ラムダを構築し `CreateVideoCapturer` に渡している:

```cpp
std::function<void(const webrtc::VideoFrame& frame)> on_frame;
if (on_capturer_frame_) {
  on_frame = [on_frame =
                  on_capturer_frame_](const webrtc::VideoFrame& frame) {
    sora_conf::VideoFrame f = VideoFrameToConfig(frame);
    on_frame(jsonif::to_json(f));
  };
}
CreateVideoCapturer(..., on_frame, ...);
```

`on_capturer_frame_` は値キャプチャされ、以降キャプチャラ内部はこのコピーを保持し続ける。`SetOnCapturerFrame(nullptr)` を Connect 後に呼び出しても、ネイティブ側の `on_capturer_frame_` 自体は null に更新されるが、キャプチャラにインストール済みのラムダは古いコピーを叩き続けるため、キャプチャラからのコールバックは止まらない。

C# 側 `SoraUnitySdkExamples/Assets/SoraUnitySdk/Sora.cs` の `OnCapturerFrame` setter は次のような順序で処理する:

```csharp
set {
    onCapturerFrame = value;                                    // 先に C# 側フィールドを null にする
    sora_set_on_capturer_frame(p, value == null ? null : CapturerFrameCallback, GCHandle.ToIntPtr(selfHandle));
}
```

キャプチャラ内部のラムダが古いコピーを保持し続けるのに対し、C# 側は既に `onCapturerFrame = null;` になっている。次の native callback が来ると `CapturerFrameCallback` が `sora!.onCapturerFrame!(frame)` を実行し、force-unwrap した null 参照で NullReferenceException が発火する。

同じパターンで `on_handle_audio_` も値渡しされ (`Sora::CreateADM` から `UnityAudioDevice` のコンストラクタへコピーされる)、C# 側 `HandleAudioCallback` も `sora!.onHandleAudio!(...)` の force-unwrap を使うため、Connect 後に `Sora.OnHandleAudio = null` を設定すると `on_capturer_frame_` と同等の NRE 経路が存在する。ただし本 issue の対象は `on_capturer_frame_` のみとし、`on_handle_audio_` の修正は対象外とする (同じ NRE 経路が残る)。

また `Sora::SwitchCamera` も同じパターンで on_frame ラムダを構築している。SwitchCamera は接続中にカメラを切り替える API であり、新キャプチャラには「その時点の」`on_capturer_frame_` が再び値キャプチャされるため、SwitchCamera 後に呼んだ `SetOnCapturerFrame` の変更も反映されない。

on_frame が実際に呼ばれる経路とスレッドは次のとおり。

- `capturer_type == 0` (DeviceCamera) のうち on_frame をサポートする実装 (macOS の `MacCapturer`、Windows の `DeviceVideoCapturer`、Linux の `V4L2VideoCapturer` など) では、キャプチャスレッドから `sora::ScalableVideoTrackSource::OnCapturedFrame` 経由で `config_.on_frame` が呼ばれる。`Sora::CreateVideoCapturer` が渡す `signaling_thread` は Android の `AndroidCapturer` 向けであり、on_frame の呼び出しスレッドを決めるものではない
- `capturer_type == 1` (UnityCamera) と `capturer_type == 2` (Texture) は `UnityCameraCapturer` が使われ、Unity レンダースレッドから `Sora::RenderCallback` → `UnityCameraCapturer::OnRender` → `OnCapturedFrame` の順で呼ばれる
- Android の `AndroidCapturer` は on_frame を受け取らないため、`OnCapturerFrame` は呼ばれない (C# 側の remarks に「Android ではこのコールバックを利用できません」と明記済み)

ただし `src/sora.cpp` の `Sora::CreateVideoCapturer` の UnityCamera / Texture 分岐は `UnityCameraCapturerConfig` を構築する際に `config.on_frame = on_frame` を設定していない。

```cpp
  } else {
    // Unity のカメラからの映像を使う
    UnityCameraCapturerConfig config;
    config.context = unity_context;
    config.unity_camera_texture = unity_camera_texture;
    config.width = video_width;
    config.height = video_height;
    return UnityCameraCapturer::Create(config);
  }
```

そのため UnityCamera / Texture 経路では on_frame ラムダが `UnityCameraCapturer` に渡らず、`OnCapturerFrame` は設定値に関係なく一度も呼ばれない (`sora::ScalableVideoTrackSource::OnCapturedFrame` の `if (config_.on_frame)` が空のままになる)。以前は `CapturerSink` で全キャプチャラに sink を付けていたため UnityCamera / Texture でも呼ばれていたが、`config.on_frame` 方式へ移行した際にこの分岐だけ取り残された。この状態では本 issue が目指す動的反映も成立しない。

## 設計方針

- `Sora::DoConnect` と `Sora::SwitchCamera` の on_frame ラムダで `on_capturer_frame_` を値キャプチャせず、`[weak_this = weak_from_this()]` 経由の動的読取に変更する。`Sora` は `sora_create()` で `std::make_shared` により生成されるため `weak_from_this()` が有効である

```cpp
auto on_frame = [weak_this = weak_from_this()](const webrtc::VideoFrame& frame) {
  auto self = weak_this.lock();
  if (!self) {
    return;
  }
  // ロックを取ってコールバックをローカル変数へコピーし、ロック解放後に呼び出す
  std::function<void(std::string)> on_capturer_frame;
  {
    std::lock_guard<std::mutex> guard(self->callback_mutex_);
    on_capturer_frame = self->on_capturer_frame_;
  }
  if (on_capturer_frame) {
    sora_conf::VideoFrame f = VideoFrameToConfig(frame);
    on_capturer_frame(jsonif::to_json(f));
  }
};
```

- これにより `SetOnCapturerFrame(nullptr)` を Connect 後に呼ぶと、次回 on_frame ではローカルコピーが空になり呼び出しがスキップされる
- on_frame ラムダは現在値に関わらず常に構築して `CreateVideoCapturer` に渡す。現状の `if (on_capturer_frame_) { on_frame = ... }` という構築時ガードは除去する (Connect 後に初めて `SetOnCapturerFrame` でコールバックを設定するケースでも動的に反映されるようにするため)
- `Sora::CreateVideoCapturer` の UnityCamera / Texture 分岐でも `config.on_frame = on_frame` を設定する。これにより UnityCamera / Texture 経路でも `OnCapturerFrame` が呼ばれ、本 issue の動的反映が成立する (Android の `AndroidCapturer` は on_frame を持たないため対象外)。この経路の on_frame は `UnityCameraCapturer::OnRender` が `mutex_` を保持したまま呼ぶため、ユーザーコールバックから `SwitchCamera` を呼ぶと `Stop()` のロック取得でデッドロックし得る
- 動的読取化に伴い `on_capturer_frame_` の読み書きが並行する。書き込み側は `SetOnCapturerFrame` (Unity スレッド)、読み取り側は on_frame (DeviceCamera はキャプチャスレッド、UnityCamera / Texture は Unity レンダースレッド) であり、`std::function` の並行 read / write は data race (UB) になる。`sora.h` に `std::mutex callback_mutex_` を追加し、`SetOnCapturerFrame` と on_frame の両側でロックする。on_frame 内ではロックを取って `on_capturer_frame_` をローカル変数へコピーしてからロックを解放し、コピーを呼び出す。ロック保持中のユーザーコールバック呼び出しは deadlock の恐れがあるため行わない
- 同時に C# 側 `CapturerFrameCallback` の force-unwrap `sora!.onCapturerFrame!(frame)` に null チェックを追加する (`sora?.onCapturerFrame?.Invoke(frame)`)
- `on_handle_audio_` の修正は本 issue の対象外とする

## 完了条件

- Connect 後に `Sora.OnCapturerFrame = null` を設定しても NRE が発生しない (SwitchCamera でキャプチャラを再作成した場合も含む)
- Connect 前に設定した `OnCapturerFrame` も、on_frame をサポートする経路で呼ばれる
- `SetOnCapturerFrame` で設定した `on_capturer_frame_` の値が、on_frame をサポートする経路 (DeviceCamera / UnityCamera / Texture) のコールバックに動的に反映される (Android は対象外)
- `SetOnCapturerFrame` (Unity スレッド) と on_frame 呼び出し (キャプチャスレッドまたは Unity レンダースレッド) が並行しても data race (未定義動作) が発生しない
- C# 側 `CapturerFrameCallback` が `sora?.onCapturerFrame?.Invoke(frame)` になり、null 参照で例外が発生しない
- `CHANGES.md` の `## develop` に次の 2 件を追記する
  - `[FIX] SetOnCapturerFrame が Connect 後の null 化で NRE を起こす問題を修正する`
  - `[FIX] UnityCamera / Texture キャプチャ利用時に OnCapturerFrame が呼ばれない問題を修正する`
