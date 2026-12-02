# OnDisconnect の renderer_.reset() を Unity スレッドに寄せる

- Priority: High
- Created: 2026-08-27
- Branch: feature/fix-on-disconnect-renderer-reset-thread
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`Sora::OnDisconnect` が IO スレッド上で `renderer_.reset()` を呼び出す実装を、Unity スレッドで実行するように寄せる。現状は Signaling 切断処理全体をブロックし、Unity スレッドで並行して呼ばれる `GetVideoTrackFromVideoSinkId` と race する。

## 現状

`src/sora.cpp` の `Sora::OnDisconnect` は SoraSignalingObserver のコールバックとして IO スレッドから呼ばれる（`SoraSignaling::SendOnDisconnect` が `ioc_` に post して呼び出す。`ioc_` は `Sora` の io_thread_ が `run()` する）。この中で `renderer_.reset()` を実行しているが、以下の問題がある。

- `UnityRenderer::Sink` のデストラクタは `deleting_ = true` セット後に `updating_` が false になるまで 10 ms 単位でスピン待ちする（`src/unity_renderer.cpp` の `~Sink`）。待ちに上限はなく、テクスチャ更新の Begin / End が発火しない場合は待ち続ける
- IO スレッド上でこのスピンが発生すると、Signaling の切断処理全体が長時間ブロックされる
- Unity スレッドで並行して `GetVideoTrackFromVideoSinkId` などが呼ばれる場合、renderer_ が保持するコンテナへの操作と race する
- Sink の Native TextureUpdateCallback もこの間に発火しうる

## 設計方針

- `renderer_.reset()` を `PushEvent` に包み、DispatchEvents 経由で Unity スレッド上で実行する
- IO スレッドは PushEvent 後速やかに OnDisconnect を返し、Signaling 切断処理を先に進められるようにする
  - `PushEvent` は `event_mutex_` で保護されたキューへの追加だけを行い `ioc_` に依存しないため、既存の `ioc_->stop()` の位置は変えなくてよい
- 本 issue の対象は「OnDisconnect 起因の `renderer_.reset()` のスレッド移動」のみ
  - 本 issue で変更しない IO スレッドからの `renderer_` アクセスは `Sora::DoSwitchCamera`（`Sora::SwitchCamera` から `boost::asio::post` されたハンドラ）と `Sora::OnSetOffer`（offer 受信時の映像トラックの `renderer_->AddTrack`。`Sora::OnDisconnect` と同じく `ioc_` 経由で実行される）の 2 つである（`~Sora` の `renderer_.reset()` が IO スレッドや signaling スレッドで走る経路は完了条件で対象外とする）
  - `Sora::DoSwitchCamera` は「SwitchCamera の future 待機によるデッドロックを解消する」issue (0029) の late 実行ガードと合わせて扱う
  - `Sora::OnSetOffer` は `ioc_->stop()` 後には実行されないため、OnDisconnect 起因の reset とは並行しない
- on_disconnect コールバックと reset の実行順を規定する
  - PushEvent に包んだラムダ内で `on_disconnect_` コールバックを**先に**実行し、その後に `renderer_.reset()` を実行する。ユーザーの on_disconnect ハンドラ実行中は renderer_ が生存し、ハンドラ内からの `GetVideoTrackFromVideoSinkId` 系の後始末が安全になる
  - ハンドラ内で `Sora.Dispose()` が呼ばれても、`Sora::DispatchEvents` が `shared_from_this()` を保持しているため `~Sora` は DispatchEvents の終了後まで走らない。したがってラムダ内の `renderer_.reset()` が `~Sora` と競合することはない
- 遅延した reset が新しい接続の `renderer_` を破棄しないようにする
  - `Sora::DoConnect` は `renderer_.reset(new UnityRenderer())` で `renderer_` を差し替える。同じ `Sora` で `Connect` を呼び直した場合（`on_disconnect` ハンドラ内からの再接続を含む）、`Sora::OnDisconnect` が積んだ reset イベントが後から実行され、新しい接続の `renderer_` を破棄してしまう
  - `Sora` に世代番号（例: `uint64_t renderer_generation_`）を持たせ、`Sora::DoConnect` で `renderer_` を差し替えるたびにインクリメントする。`Sora::OnDisconnect` は reset イベントにその時点の世代番号を捕捉し、ラムダ内で世代番号が一致するときだけ `renderer_.reset()` を実行する。世代番号が一致しない場合、旧 `renderer_` は `Sora::DoConnect` の差し替えで Unity スレッド上に破棄済みである
  - `renderer_.get()` のポインタ比較では、旧 `UnityRenderer` の解放後に新 `UnityRenderer` が同じアドレスへ配置されると誤って破棄するため、世代番号で判定する
- reset 後の Unity スレッドからのアクセスにも null ガードを入れる
  - `Sora::GetVideoTrackFromVideoSinkId` / `Sora::GetVideoSinkIdFromVideoTrack` は `renderer_` が null のまま operator-> すると SEGV する。両関数の先頭で `renderer_ == nullptr` を判定し、null なら `nullptr` / `0` を返す（C# 側の `Sora.GetVideoTrackFromVideoSinkId` は既存の `InvalidOperationException` 経路に乗る）
  - `SoraSample.cs` の `OnRemoveTrack` は `Sora::OnRemoveTrack` のガードにより `renderer_` 破棄後は呼ばれないため、`InvalidOperationException` は発生しない。0034 は現行実装でこの例外が成立しないとして closed 済みであり、本 issue で C# サンプルを変更する必要はない
  - `Sora::OnTrack` / `Sora::OnRemoveTrack` の PushEvent ラムダ内でも `renderer_` に operator-> するため、`renderer_ == nullptr` なら早期 return するガードを入れる。reset 後にこれらのイベントが dispatch される場合でも SEGV させないための防御的ガードである
    - ガードはラムダ先頭に置き、`renderer_` を使う映像系の処理に加えて `connection_ids_` の更新と `on_media_stream_track_` / `on_remove_media_stream_track_` も実行しない。reset 後は切断済みであり、これらのコールバックを呼ぶ必要がないため
- Unity スレッドで ~Sink のスピン待ちが発生する点は許容する
  - 現行の `~Sink` の待ちは上限がなく、テクスチャ更新の Begin / End が発火しない場合は Unity スレッドが待ち続ける。通常はテクスチャ更新 1 回分（数十 ms オーダー）で解消する
  - この上限なしの待ちをタイムアウト付きにするのは「UnityRenderer::Sink デストラクタの busy-wait を condition_variable に置き換える」issue (0055) の範囲であり、本 issue では変更しない
  - 0011 の shared_ptr 化により `~Sink` が Unity のレンダースレッド上で走り得る点は 0011 の範囲であり、本 issue では扱わない
  - IO スレッドをブロックしないことの方が重要であるため、Unity スレッド側の待ちは許容する

## 完了条件

- `Sora::OnDisconnect` で `renderer_.reset()` が Unity スレッド上（DispatchEvents 内）で実行されるようになっている
- OnDisconnect 起因の `renderer_.reset()` で IO スレッド上に Sink デストラクタのスピン待ちが発生しない（`Sora::GetStats` などが `shared_from_this()` を捕捉したコールバックの終了時に `~Sora` が IO スレッドや signaling スレッドで走る経路は対象外）
- on_disconnect ハンドラ実行中は renderer_ が生存し、ハンドラ内からの `GetVideoTrackFromVideoSinkId` 系呼び出しがクラッシュしない
- `renderer_` 破棄後（null）に Unity スレッドから `GetVideoTrackFromVideoSinkId` / `GetVideoSinkIdFromVideoTrack` が呼ばれても SEGV しない
- reset 後に `OnTrack` / `OnRemoveTrack` イベントが dispatch されても SEGV しない
- OnDisconnect 起因の renderer_ の破棄が IO スレッドと Unity スレッドの間で race しない（`DoSwitchCamera` と `OnSetOffer` の IO スレッドアクセスは対象外）
- 同じ `Sora` で `Connect` を呼び直した場合に、遅延した reset が新しい接続の `renderer_` を破棄しない（世代番号が一致しない場合は reset しない）
- `CHANGES.md` の `## develop` に `[FIX]` を追記する
