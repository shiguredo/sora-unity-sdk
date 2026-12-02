# UnityRenderer::Sink デストラクタの busy-wait を condition_variable に置き換える

- Priority: Medium
- Created: 2026-08-27
- Branch: feature/update-sink-destructor-cond-var
- Polished: 2026-12-03

## 目的

`src/unity_renderer.cpp` の `UnityRenderer::Sink` デストラクタが `updating_` フラグをポーリングしている実装を、`std::condition_variable::wait_for` による上限付きの待機に置き換えて、異常状態でも `Sink` を破棄するスレッド (Unity メインスレッドや IO スレッドなど) が無限フリーズしないようにする。

## 現状

`UnityRenderer::Sink` のデストラクタは `deleting_` フラグをセットした後、`while (updating_) sleep_for(std::chrono::milliseconds(10))` で `updating_` が false になるまで無限にポーリングする。

`updating_` は `TextureUpdateCallback` の Begin 分岐で true になり、End 分岐で false に戻る。ただし Begin 分岐は `deleting_` が立っているときは更新を始めずに `updating_ = false` に戻して return する。また `GetFrameBuffer()` が null を返した場合も `texData` を設定せずに return するため、`updating_` は true のまま残る。

現行コードでは、デストラクタのポーリングは次の Begin イベントが発火すれば抜け得る。ただし 0011 の shared_ptr 化後は、破棄中の `Sink` を Begin が参照できなくなるため、この経路では抜けられなくなる。

レンダースレッドが停止しているケースや、Unity 側のエラーで texture 更新のコールバックが発火しなくなるケースでは、`updating_` が true のまま End が来ず、この待ちが永久に終わらず `Sink` を破棄するスレッドがフリーズする。

`Sink` を破棄する主な経路は、Unity メインスレッド (`UnityRenderer::RemoveTrack` と `Sora::DoConnect` の `renderer_.reset()`)、IO スレッド (`Sora::OnDisconnect` の `renderer_.reset()`。0030 実装前)、レンダースレッド (0011 の shared_ptr 化後) である。`~Sora` の `renderer_.reset()` は最後の `shared_ptr<Sora>` を手放したスレッドで走るため、これら以外のスレッドでも `Sink` が破棄され得る。

上限のないポーリングであるため、一度この状態に入ると `Sink` を破棄したスレッドは復旧せず、利用者は Unity プロセスの強制終了以外に復旧手段がない。

## 設計方針

- `deleting_` / `updating_` は `std::atomic<bool>` から `bool` に変更し、`frame_buffer_` を保護する既存の `mutex_` とは別の `std::mutex` で保護する。待機と通知には `std::condition_variable` を使う
- デストラクタはロック内で `deleting_ = true` を立てた後、`cv.wait_for(lock, std::chrono::milliseconds(100), [this] { return !updating_; })` で最大 100 ms 待つ
  - 100 ms は通常のテクスチャ更新 1 回分 (数十 ms オーダー) に余裕を持たせた上限であり、レンダースレッドが停止していても Unity メインスレッドや IO スレッドを長時間止めない
- タイムアウトした場合は英語のログメッセージで `RTC_LOG(LS_ERROR)` を出した上でデストラクタを続行する（アプリケーションを止めない）
- `TextureUpdateCallback` は End 分岐で mutex を取って `updating_ = false` にしてから `cv.notify_all()` する
- `TextureUpdateCallback` の Begin 分岐は mutex を取って `deleting_` を確認し、立っているときは現状と同様に更新を開始せず `updating_ = false` にしてから `cv.notify_all()` して return する
- `TextureUpdateCallback` の Begin 分岐は `GetFrameBuffer()` が null を返した場合も、mutex を取って `updating_ = false` にしてから `cv.notify_all()` して return する（texData を設定しないため End が来ない可能性があり、デストラクタを無駄にタイムアウトさせない）
- 0011 の設計では `TextureUpdateCallback` が `shared_ptr` を保持している間は `~Sink` が走らない。そのため `deleting_` を立てた後に Begin / End が `Sink` を参照して `updating_` を false にすることはなく、`~Sink` の待機は `cv.notify_all()` では解消されずタイムアウトで終わる。`cv.notify_all()` は 0011 の実装形状が変わった場合に備えた防御として残す
- 0011 の設計は「`~Sink` がレンダースレッド上で走る場合は `updating_` の待機をスキップする」を含むため、このスキップを維持し、本 issue の cv 待機はそれ以外の経路にだけ適用する
- `IdPointer::Lookup` と `Sink` 生存保証の race は「UnityRenderer Sink の TextureUpdateCallback race による SEGV を修正する」issue (0011) の対象であり、本 issue では変更しない。タイムアウトして続行する場合の `temp_buf_` の解放方法も 0011 の設計に従う
  - 本 issue は 0011 の完了後に実装する。0011 の `Lookup` が `shared_ptr` を返す設計（`TextureUpdateCallback` が保持している間は `Sink` が破棄されない）が前提であり、0011 未実装のまま本 issue を実装すると、タイムアウトしてデストラクタを続行した時点で、進行中の更新が破棄済み `Sink` を触る UAF を新たに作る

## 完了条件

- `~Sink` に無限ポーリングが残っていない
- タイムアウト時に英語のログを出しながら続行する経路が実装されている
- `GetFrameBuffer()` が null を返す Begin 分岐で `updating_` が true のまま残らない
- 0011 のレンダースレッド上の待機スキップが維持され、レンダースレッドが `~Sink` の待機で止まらない
- 通常のトラック増減で Sink が正しく破棄され、Unity 側の描画に回帰がない
- `CHANGES.md` の `## develop` に `[FIX] UnityRenderer::Sink デストラクタの無限待機によるフリーズを修正する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
