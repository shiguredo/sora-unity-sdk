# Metal キャプチャで MTLTexture をリークする問題を修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-metal-texture-leak
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

macOS / iOS で `UnityCameraCapturer` が使う `MetalImpl` が `MTLTexture` をリークする問題を修正する。`CMakeLists.txt` に `-fobjc-arc` の指定がなく MRC (Manual Retain Count) 環境でビルドされているため、明示的な release が必要にも関わらず解放が行われていない。

## 現状

`src/unity_camera_capturer.h` の `UnityCameraCapturer::MetalImpl` にはデストラクタの宣言・実装がない。同じヘッダの `D3D12Impl` / `VulkanImpl` / `OpenglImpl` にはデストラクタが宣言され、自前で生成したリソースの解放処理を持っている。`D3D11Impl` もデストラクタを持たないが、これは Windows 側の別 issue (`issues/0009-bug-fix-d3d11-texture-leak.md`) で扱う。

`src/unity_camera_capturer_metal.mm` の `MetalImpl::Init` では `newTextureWithDescriptor:` メソッドで `id<MTLTexture>` を生成し、`void*` にキャストして `frame_texture_ = tex2;` として保存している:

```objc
auto tex2 = [device newTextureWithDescriptor:descriptor];
frame_texture_ = tex2;
```

Cocoa の命名規則により `new` プレフィックスで始まるメソッドは retainCount 1 で返る (呼び出し側が release する責任を持つ)。`CMakeLists.txt` に `-fobjc-arc` の指定はなく、macOS / iOS ターゲット両方とも MRC でビルドされているため、`release` を明示的に呼ばない限り MTLTexture は解放されない。

`MetalImpl` のデストラクタが存在しないため、`Sora::~Sora` による破棄時だけでなく、`Sora::DoConnect` や `Sora::SwitchCamera` でキャプチャラを差し替えるたびにも MTLTexture がリークする。いずれの経路でも旧 `UnityCameraCapturer` が破棄され、その `capturer_` (`std::unique_ptr<Impl>`) 経由で `MetalImpl` が破棄される。

## 設計方針

- `src/unity_camera_capturer.h` の `MetalImpl` の `public:` の先頭に `~MetalImpl() override;` を宣言する
- `src/unity_camera_capturer_metal.mm` に以下のようなデストラクタを実装する

```objc
UnityCameraCapturer::MetalImpl::~MetalImpl() {
  if (frame_texture_ != nullptr) {
    [(id<MTLTexture>)frame_texture_ release];
    frame_texture_ = nullptr;
  }
}
```

- `frame_texture_` は `MetalImpl` が所有するテクスチャなので `release` する。`camera_texture_` は Unity が所有するテクスチャなので `release` してはいけない
- 併せて `MetalImpl` のメンバを `D3D11Impl` / `D3D12Impl` と同様にデフォルト初期化する (`context_ = nullptr` / `camera_texture_ = nullptr` / `frame_texture_ = nullptr` / `width_ = 0` / `height_ = 0`)
- 本 issue は MRC 前提の即時修正である。`issues/0074-change-arc-metal-capture.md` の ARC 対応で `-fobjc-arc` が有効になると `release` の直接呼び出しはコンパイルエラーになるため、デストラクタと `release` は 0074 の実装時にストロング参照へ置き換えられる。0074 が先に実装された場合は本 issue でデストラクタと `release` を追加する必要はないため、実装着手時に 0074 の状態を確認する

## 完了条件

- `src/unity_camera_capturer.h` の `MetalImpl` の `public:` の先頭に `~MetalImpl() override;` が宣言され、`src/unity_camera_capturer_metal.mm` に実装されている
- `~MetalImpl` が `frame_texture_` を `release` して `nullptr` にし、`camera_texture_` は `release` しない
- `MetalImpl` のメンバがデフォルト初期化され、`Init` 未実行のまま破棄されてもデストラクタが安全に動作する
- macOS と iOS の両方で `Connect` / `SwitchCamera` を繰り返し実行しても MTLTexture の生成数と解放数が一致することを Instruments 等で確認する
- `CHANGES.md` の `## develop` に `[FIX] macOS / iOS Metal キャプチャの MTLTexture リークを修正する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
