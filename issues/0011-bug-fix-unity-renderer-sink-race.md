# UnityRenderer Sink の TextureUpdateCallback race による SEGV を修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-unity-renderer-sink-race
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`UnityRenderer::Sink::TextureUpdateCallback` が Unity のレンダースレッドから呼ばれるが、同時にトラックの削除で `~Sink` が走ると use-after-free を引き起こし SEGV する既知のバグを修正する。ソース本体に `TODO(melpon)` として race の存在が明記されており、Unity 上でトラックの追加・削除を高頻度に繰り返すシナリオで踏む可能性がある。

## 現状

`src/unity_renderer.cpp` の `UnityRenderer::Sink::TextureUpdateCallback` は Unity のレンダースレッドから呼ばれ、以下の流れで実行される:

```cpp
Sink* p = (Sink*)IdPointer::Instance().Lookup(params->userData);
if (p == nullptr) {
  return;
}
// TODO(melpon): p を取得した直後、updating_ = true にするまでの間に Sink が削除されたら
// セグフォしてしまうので、問題になるようなら Lookup の時点でロックを獲得する必要がある

if (p->deleting_) {
  p->updating_ = false;
  return;
}
p->updating_ = true;
```

`~Sink` は次のように動作する:

```cpp
deleting_ = true;
while (updating_) {
  std::this_thread::sleep_for(std::chrono::milliseconds(10));
}
```

`IdPointer::Lookup` は内部で `mutex_` を取っており、ここまでは安全に `Sink*` を返す。しかし Lookup が return した直後、Unity のメインスレッドで `RemoveTrack` などから `~Sink` が完走する race window が存在する。この window で `~Sink` が完走した後にレンダースレッドが `p->deleting_` / `p->updating_ = true` を触ると、既に破棄されたメモリへの UAF となる。

さらに `~Sink` は無限ループの busy-wait でスピンしており、`updating_` が false になるまで 10ms 単位で回すため、異常時に Unity メインスレッドをフリーズさせる副作用もある。

## 設計方針

- `IdPointer::Lookup` の設計を変更し、生ポインタではなく `std::shared_ptr<Sink>` を返す形にする
  - `Sink` を `enable_shared_from_this` にし、`IdPointer` は `weak_ptr` を保持する
  - `Lookup` は `weak_ptr::lock()` で `shared_ptr` を返し、呼び出し側が保持している間は Sink の寿命が延びる
  - これにより `TextureUpdateCallback` 内で Sink が破棄されない保証を得られる
- `weak_ptr::lock()` が成功するには Sink を `shared_ptr` で所有している必要があるため、`UnityRenderer::sinks_` の所有権を `std::unique_ptr` から `std::shared_ptr` に変更する
  - `AddTrack` / `RemoveTrack` / `ReplaceTrack` も shared_ptr ベースに追随させる
  - コンストラクタ内の `Register(this)` は `shared_from_this()` が使えないため、Sink を `shared_ptr` で生成してから `Register` する形に変更する
- shared_ptr 化により、`~Sink` が Unity のレンダースレッド上で走る経路が新たにできる点を設計に含める
  - `RemoveTrack` や `~UnityRenderer` が `sinks_` から Sink を外した時点で `TextureUpdateCallback` が `shared_ptr` を保持していると、そのコールバックが最後の参照となり、コールバックの終了時にレンダースレッド上で `~Sink` が走る
  - Begin コールバックの終了時にこれが起きると `updating_` は true のままで、`~Sink` の `while (updating_)` は End イベントを待つ。しかし End イベントも同じレンダースレッドで発行されるため、レンダースレッドが `~Sink` で止まっている間は End が来ず、待ちが解消されない
  - 現状は `sinks_` が `std::unique_ptr` で所有しているため、`~Sink` は `sinks_` を操作するスレッド (Unity スレッド。0030 実装前は OnDisconnect の IO スレッドも含む) でしか走らない。0030 はこの前提で「Unity スレッドで ~Sink のスピン待ちが発生する点は、テクスチャ更新 1 回分（数十 ms オーダー）で bounded」と評価しているが、shared_ptr 化によりこの前提が崩れる
  - 0055 (`UnityRenderer::Sink` デストラクタの busy-wait を condition_variable に置き換える) のタイムアウト付き待機はこの停止を bounded にするだけであり、0055 には `Milestone:` が無く 0011 より後に実装されるとは限らないため、0011 単体でレンダースレッドが止まらないようにする
  - `TextureUpdateCallback` の実行中に `~Sink` が走る場合、そのコールバックが最後の参照であり `updating_` を操作する他のコールバックは同時に走っていないため、`updating_` の待機をスキップしてよい。スレッドローカルのフラグで `TextureUpdateCallback` の中から呼ばれたことを判定するなどの方法がある
  - 待機をスキップする場合、Begin と End の間に Sink が破棄されると End の `Lookup` が nullptr になり `temp_buf_` が解放されない。この経路での `temp_buf_` の解放方法 (Begin で得た `shared_ptr` を End まで保持し、`updating_` が false になってから手放す等) も決める
- `IdPointer` の変更は `UnityRenderer::Sink` だけでなく `Sora` の `RenderCallbackStatic` からの Lookup にも同じ問題があるため、両者で一貫した設計にする
  - 0011 が先に実装される場合は本 issue で API 形状を決めてよい。0014 (`Sora::RenderCallbackStatic` と `~Sora` の race による UAF を修正する) は「先に実装された側の形状に従う」と定めているため、0011 の形状に合わせる
  - API 形状はテンプレート化 `IdPointer<T>` または個別ラッパーとする
  - テンプレート化する場合、`src/sora.cpp` の `Register` / `Unregister` / `Lookup` 呼び出しはそのままではビルドできない。`Sora::Sora` の `Register(this)` もコンストラクタ内では `shared_from_this()` が使えないため、`sora_create` 側で `std::make_shared` した後に登録する形へ移す必要がある。このビルドを維持するための最小限の追随は本 issue に含める
  - `Sora::RenderCallbackStatic` が `shared_ptr` を保持したまま `RenderCallback()` を呼ぶことの確認と、Sora 側の race の解消は 0014 の範囲とする
- `~Sink` の busy-wait を `std::condition_variable` ベースに置き換える対応は、0055 の Sink デストラクタの busy-wait 置き換えに委ねる (本 issue の対象外)
- `deleting_` / `updating_` は既に `std::atomic<bool>` であり、shared_ptr 化により UAF そのものが消えるため、atomic 化の追加対応は不要

## 完了条件

- `IdPointer::Lookup` が破棄済み `Sink` を返さないことを設計レベルで保証する (shared_ptr / weak_ptr)
- `UnityRenderer::Sink::TextureUpdateCallback` の TODO コメントが解消されている
- `~Sink` が Unity のレンダースレッド上で走っても、`updating_` の待機でそのスレッドが止まったままにならない
- `Sora` 側の `RenderCallback` によるカメラ描画と、`Sora.Dispose()` 時の破棄に回帰が無い
- Unity 上でトラック追加・削除を高頻度に繰り返す手動のソークテストで SEGV が発生しないことを確認する
- `CHANGES.md` の `## develop` に `[FIX] UnityRenderer::Sink::TextureUpdateCallback の race による SEGV を修正する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
