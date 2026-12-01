# Sora::RenderCallbackStatic と ~Sora の race による UAF を修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-render-callback-idpointer-race
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

Unity のレンダースレッドから呼ばれる `Sora::RenderCallbackStatic` が、`IdPointer::Lookup` で `Sora*` を得た直後に `~Sora` が完走すると use-after-free を引き起こす。Sora を破棄する `Sora.Dispose()` を実行するタイミングと Unity レンダースレッドのフレーム描画が競合するため、通常運用でも踏みうる致命的な UAF。

## 現状

`src/sora.cpp` の `Sora::RenderCallbackStatic` は次のように `IdPointer::Lookup` で自身を検索する:

```cpp
void Sora::RenderCallbackStatic(int event_id) {
  auto sora = (Sora*)IdPointer::Instance().Lookup(event_id);
  if (sora == nullptr) {
    return;
  }

  sora->RenderCallback();
}
```

`~Sora` の先頭では次のように `IdPointer::Unregister` を呼んで自身をマップから外す:

```cpp
Sora::~Sora() {
  RTC_LOG(LS_INFO) << "Sora object destroy started";

  IdPointer::Instance().Unregister(ptrid_);

  renderer_.reset();
  ...
}
```

`IdPointer::Lookup` と `IdPointer::Unregister` は同じ `mutex_` で保護されているため、Lookup 中に Unregister が完了することはない。しかし Lookup が return した直後 `sora->RenderCallback()` を実行する前に、Unity のメインスレッドで `SoraWrapper` を `delete` し `Sora` の shared_ptr の最後の参照が落ちて `~Sora` が完走してしまうと、Lookup で得た `Sora*` は既に破棄済みメモリを指すことになる。

`RenderCallback` が触るのは `capturer_` と `capturer_type_` であり、`~Sora` が完走すると `Sora` のメモリ自体が解放されるため、破棄済みメモリの `capturer_` / `capturer_type_` を読む未定義動作になる。`capturer_` が非 null の値として読まれると `UnityCameraCapturer::OnRender()` の呼び出しで SEGV する。`unity_adm_` は `ProcessAudio` が触るメンバで、`RenderCallback` からは触らない。

`SoraWrapper` は `std::shared_ptr<sora_unity_sdk::Sora>` を保持しており、通常運用では `sora_destroy` (`delete wsora`) が最後の参照を落として `~Sora` が走る。`Sora::GetStats` などが `shared_from_this()` を捕捉したコールバックを残している場合は、そのコールバックの終了時に最後の参照が落ち、`~Sora` はそのスレッド上で走る。いずれの経路でも、`Lookup` の直後に `~Sora` が完走すると同じ race window が開く。

## 設計方針

- `Sora` 用の ID 管理を weak_ptr ベースに変更する
  - `Sora` を `enable_shared_from_this` にする (既にそうなっている)
  - `Sora` 用の `IdPointer` は `void*` ではなく `std::weak_ptr<Sora>` を保持する
  - `Sora` 用の `Lookup` は `weak_ptr::lock()` で `shared_ptr<Sora>` を返し、呼び出し側が保持している間は Sora の寿命が延びる
- `IdPointer` の API 形状 (テンプレート化 `IdPointer<T>` か個別ラッパーか) は、0011 (`UnityRenderer Sink の TextureUpdateCallback race による SEGV を修正する`) と共通で設計し、先に実装された側の形状に従う
  - 0011 が先に実装される場合: 0011 が導入した形状に従う。0011 はテンプレート化に伴う `src/sora.cpp` のビルド維持 (登録を `sora_create` へ移す等) を自 issue に含めるとしているため、本 issue は `RenderCallbackStatic` での `shared_ptr<Sora>` 保持と Sora 側の race 解消に絞る
  - 0011 が未実装のまま本 issue を先に実装する場合: `UnityRenderer::Sink` は `std::unique_ptr` 所有で `shared_from_this()` を持たないため、既存の `void*` ベースの `IdPointer` を Sink 用に残し、`Sora` 用に weak_ptr ベースの型付き `IdPointer` を追加する (名前が衝突する場合は既存側を Sink 専用の名前へ改名する)。Sink 側の呼び出しを新しい形状へ移行するのは 0011 の範囲とする
  - `UnityRenderer::Sink::TextureUpdateCallback` の変更自体は 0011 の範囲であり、本 issue では変更しない
- `Sora::Sora` のコンストラクタ (src/sora.cpp) 内の `Register(this)` は、コンストラクタ内では `shared_from_this()` が使えないため weak_ptr を登録できない。登録を `std::make_shared` 後の `sora_create` (src/unity.cpp) 側へ移し、`shared_ptr` から `weak_ptr` を取得して `Register` する
  - `ptrid_` は private メンバのため、`sora_create` から登録できるように `Sora` 側へ登録用のメソッドを追加し、そこで `ptrid_` を設定する
  - 0053 (`IdPointer::Register` の counter_ 周回対策) が実装済みの場合は、0 を避ける ID 探索のループを新しい `Register` に引き継ぐ
- `RenderCallbackStatic` は Lookup で得た `shared_ptr<Sora>` をローカル変数に保持したまま `RenderCallback()` を呼び出す
  - Unity のメインスレッドが同時に `sora_destroy` を実行しても、この shared_ptr が残っている限り `~Sora` は動かない
  - shared_ptr は `RenderCallback()` の完了後に解放する
- 本 issue の修正により、`RenderCallbackStatic` が保持した `shared_ptr<Sora>` が最後の参照になる場合、`~Sora` は Unity レンダースレッド上で走る
  - `~Sora` は `renderer_.reset()` を実行し、`~Sink` は `updating_` が false になるまで busy-wait する (`src/unity_renderer.cpp`)。0011 の対応が入っていない場合、Begin と End の間に `~Sora` が走ると End が同じレンダースレッドに来なくなり、レンダースレッドが待ち続けて止まり得る
  - この停止の解消は 0011 (`~Sink` がレンダースレッド上で走っても待機で止まらないこと) と 0055 (タイムアウト付き待機) の範囲であり、本 issue では 0011 との依存を明示し、0011 と合わせて確認する

## 完了条件

- `IdPointer::Lookup` が破棄済み `Sora` を返さないことを設計レベルで保証する (weak_ptr / shared_ptr)
- `Sora.Dispose()` と Unity レンダースレッドのフレーム描画が競合しても UAF が発生しないことを確認する
- Unity Editor で Play / Stop を繰り返しても Sora の破棄と RenderCallback の race で SEGV しないことを確認する
- `Sora.Dispose()` とフレーム描画が競合して `~Sora` がレンダースレッド上で走る場合でも、`~Sink` の待機でレンダースレッドが止まったままにならない (0011 の対応と合わせて確認する)
- `CHANGES.md` の `## develop` に `[FIX] Sora::RenderCallbackStatic と ~Sora の race による UAF を修正する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
