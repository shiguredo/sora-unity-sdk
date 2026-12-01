# D3D11 キャプチャで ID3D11Texture2D を確実にリークする問題を修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-d3d11-texture-leak
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

Windows で `UnityCameraCapturer` が使う `D3D11Impl` が `ID3D11Texture2D` をリークする問題を修正する。`Connect` や `SwitchCamera` を繰り返すたびにテクスチャリソースが漏れ、長時間動作でリソースが枯渇する。正式リリース前に必ず対応が必要。

## 現状

`src/unity_camera_capturer.h` の `UnityCameraCapturer::D3D11Impl` にはデストラクタの宣言・実装がない:

```cpp
class D3D11Impl : public Impl {
  UnityContext* context_ = nullptr;
  void* camera_texture_ = nullptr;
  void* frame_texture_ = nullptr;
  int width_ = 0;
  int height_ = 0;

 public:
  bool Init(...) override;
  webrtc::scoped_refptr<webrtc::I420Buffer> Capture() override;
};
```

一方 `src/unity_camera_capturer_d3d11.cpp` の `D3D11Impl::Init` では `device->CreateTexture2D(&desc, NULL, &texture)` により参照カウント 1 の `ID3D11Texture2D*` を受け取り `frame_texture_ = texture;` として `void*` に保存している。`CreateTexture2D` が返すテクスチャは呼び出し側が `Release()` する責任を持ち、`frame_texture_` を `Release()` する箇所は現状どこにもない (`Capture` は `CopyResource` / `Map` / `Unmap` するだけ)。

同一ヘッダ内の他プラットフォーム実装 `D3D12Impl` / `VulkanImpl` / `OpenglImpl` にはいずれもデストラクタが宣言されており、自前で生成したリソースの解放処理を持っている。一方、D3D11 にはデストラクタの宣言・実装がない。`MetalImpl` も現時点ではデストラクタを持たないが、`MTLTexture` の解放は Metal 側の別 issue (`issues/0010-bug-fix-metal-texture-leak.md` / `issues/0074-change-arc-metal-capture.md`) で扱う。

`UnityCameraCapturer` の破棄経路は次のとおりで、いずれも `D3D11Impl` が破棄される時点で `frame_texture_` が解放されない:

- `Sora::DoConnect` は `capturer_` を新しいキャプチャラに置き換え、`video_track_` も新しいトラックに置き換える。旧 `video_track_` の参照が落ちると旧 `UnityCameraCapturer` が破棄され、その `capturer_` (`std::unique_ptr<Impl>`) 経由で `D3D11Impl` が破棄される
- `Sora::SwitchCamera` は旧キャプチャラを `Stop()` した後に `capturer_ = nullptr` とし、`video_track_` も差し替える。旧 `UnityCameraCapturer` の破棄は `DoConnect` と同じ経路になる
- `~Sora` は `Sora::capturer_` (`webrtc::scoped_refptr<webrtc::VideoTrackSourceInterface>`) と `video_track_` を `nullptr` にするため、最後の 1 個も同じ経路で破棄される

`Sora::capturer_` の解放は `UnityCameraCapturer` の破棄を経由し、`UnityCameraCapturer::capturer_` (`std::unique_ptr<Impl>`) が `D3D11Impl` を破棄する。しかし `Impl::~Impl()` は空なので派生側のリソースは解放されず、どの経路でも `frame_texture_` の `ID3D11Texture2D` は `Release()` されないまま残る。`Sora::capturer_` (scoped_refptr) と `UnityCameraCapturer::capturer_` (unique_ptr) は別クラスの別メンバである点に注意する。

`Init` で作られるテクスチャは `D3D11_USAGE_STAGING` / `D3D11_CPU_ACCESS_READ` の BGRA テクスチャで、1 回あたり `width * height * 4` バイトを確保する。1920x1080 なら 1 回あたり約 7.9 MiB、100 回で約 790 MiB が積み上がる。ステージングテクスチャはシステムメモリ側に確保されるため、GPU の専用メモリ使用量だけを見ていると気付きにくい。

## 設計方針

- `src/unity_camera_capturer.h` の `D3D11Impl` にデストラクタを宣言する。`D3D12Impl` と同じく `public:` の先頭に `~D3D11Impl() override;` を置く
- `src/unity_camera_capturer_d3d11.cpp` に以下のようなデストラクタを実装する

```cpp
UnityCameraCapturer::D3D11Impl::~D3D11Impl() {
  if (frame_texture_ != nullptr) {
    static_cast<ID3D11Texture2D*>(frame_texture_)->Release();
    frame_texture_ = nullptr;
  }
}
```

- `Impl::~Impl()` は virtual なので、`std::unique_ptr<Impl>` 経由の破棄で `~D3D11Impl` が呼ばれる。ヘッダでは `override` を付けて宣言する
- `frame_texture_` は `D3D11Impl` が所有するテクスチャなので `Release()` する。`camera_texture_` は Unity が所有するテクスチャなので `Release()` してはいけない (`D3D12Impl` / `VulkanImpl` / `OpenglImpl` のデストラクタも自前で生成したリソースだけを解放している)
- `Init` が `CreateTexture2D` の失敗で終わった場合や、`Init` を一度も呼ばずに破棄された場合でも `frame_texture_` は `nullptr` のままなので、nullptr チェックで安全に破棄できる
- 本 issue の対象は D3D11 のみとし、`MetalImpl` のデストラクタ追加は行わない (Metal 側の別 issue で扱う)

## 完了条件

- `src/unity_camera_capturer.h` の `D3D11Impl` に `~D3D11Impl() override;` が `D3D12Impl` と同じ位置 (`public:` の先頭) に宣言されている
- `src/unity_camera_capturer_d3d11.cpp` の `~D3D11Impl` が `frame_texture_` を `Release()` して `nullptr` にし、`camera_texture_` は `Release()` しない
- `frame_texture_` が `nullptr` の状態で破棄しても安全に動作する
- Windows で `Connect` / `SwitchCamera` を 100 回程度繰り返すソークを実行し、`ID3D11Texture2D` の生存数が反復ごとに増えないことを確認する
  - D3D11 デバッグレイヤが有効な環境では `ID3D11Debug::ReportLiveDeviceObjects` で `ID3D11Texture2D` が増えていないことを確認する
  - デバッグレイヤを有効にできない場合は、ソーク中のプロセス (またはシステム) のメモリ使用量が 100 回後に増加しないことを確認する。ステージングテクスチャはシステムメモリ側に確保されるため、GPU の専用メモリだけを見ても検出できない
- 他プラットフォーム実装 (`D3D12Impl` / `VulkanImpl` / `OpenglImpl`) と対称な構造になっている
- `CHANGES.md` の `## develop` に `[FIX] Windows D3D11 キャプチャの ID3D11Texture2D リークを修正する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
