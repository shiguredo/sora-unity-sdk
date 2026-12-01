# OnSetOffer / DoSwitchCamera で AddTrack の RTCErrorOr を検査するように修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-addtrack-rtcerroror-check
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`Sora::OnSetOffer` と `Sora::DoSwitchCamera` が `PeerConnection::AddTrack` の `RTCErrorOr` を検査せずに使っており、AddTrack が失敗した瞬間に検出できず送信音声・映像が失われる。特に `video_result.value()` は libwebrtc の実装上 `RTC_DCHECK(ok())` を含み、DCHECK 有効ビルドではプロセスを fatal 終了させ、DCHECK 無効ビルド (リリースビルド) では空の `std::optional` を逆参照して未定義動作になる。正式リリース前に必ずエラー処理を追加する。

## 現状

`src/sora.cpp` の `Sora::OnSetOffer` は次のように `AddTrack` の戻り値を扱っている:

```cpp
if (audio_track_ != nullptr) {
  webrtc::RTCErrorOr<webrtc::scoped_refptr<webrtc::RtpSenderInterface>>
      audio_result = signaling_->GetPeerConnection()->AddTrack(audio_track_,
                                                               {stream_id_});
}
if (video_track_ != nullptr) {
  webrtc::RTCErrorOr<webrtc::scoped_refptr<webrtc::RtpSenderInterface>>
      video_result = signaling_->GetPeerConnection()->AddTrack(video_track_,
                                                               {stream_id_});
  video_sender_ = video_result.value();
}
```

`audio_result` は変数を宣言しているだけで `.ok()` チェックも `.value()` 呼び出しも一切ない。AddTrack が失敗しても検出できず、送信サイドが無音のまま接続完了する。

`video_result.value()` は libwebrtc の実装上 `RTC_DCHECK(ok())` を内包している。DCHECK 有効ビルドでは `ok() == false` の時点でプロセスを fatal 終了させ、DCHECK 無効ビルド (リリースビルド) では空の `std::optional` を逆参照して未定義動作になる。既存 sender と衝突する、PeerConnection の状態が `Closed` になっているなどのシナリオで発火する。

`Sora::DoSwitchCamera` にも同じ未検査パターンが存在する。`video_track_ == nullptr` の場合に `AddTrack` を実行し、`video_result.value()` の結果を検査せずに `video_sender_` へ代入している。

## 設計方針

- `OnSetOffer` の `audio_result` / `video_result` と `DoSwitchCamera` の `video_result` について、すべて `if (!result.ok())` で失敗を検出し、エラーを通知して以降の処理を中断する
- エラー通知は既存の `Sora::OnDisconnect` と同じ方式で `PushEvent` 経由にし、`on_disconnect_` を Unity スレッドで呼び出す
  - `OnSetOffer` と `DoSwitchCamera` は Sora IO スレッド (Unity スレッドではない) で実行されるため、`on_disconnect_` をその場で直接呼ばず、`PushEvent` に積んで `DispatchEvents` 経由で Unity スレッドから呼び出す
- エラーメッセージには失敗した track の種別 (audio / video) を含め、英語で書く (例: `AddTrack failed (audio): ...`)
- `webrtc::RTCError::message()` は `RTCError` 内部の `StringBuilder` を指す `const char*` を返すため、`PushEvent` のラムダへ渡す前に `std::string` へコピーする
  - `const char*` のままキャプチャすると、`RTCErrorOr` がスコープを抜けた時点で参照先が破棄され、Unity スレッドで `on_disconnect_` を呼ぶときに未定義動作になる

```cpp
std::string message =
    std::string("AddTrack failed (audio): ") + result.error().message();
PushEvent([this, message = std::move(message)]() {
  if (on_disconnect_) {
    on_disconnect_((int)sora_conf::ErrorCode::INTERNAL_ERROR,
                   std::move(message));
  }
});
return;
```

- 早期 return 後に `set_offer_ = true;` が実行されないよう、`OnSetOffer` 全体の制御フローを整理する
- `renderer_->AddTrack(video_track_.get())` 以降の video 系処理も `video_sender_` の失敗経路では実行されないようにする
- `DoSwitchCamera` の AddTrack 失敗時は `video_sender_` が null のままなので、`SwitchCamera` の `video_track_ = video_track;` を失敗時に実行しない
  - `SwitchCamera` は `DoSwitchCamera` の完了後に `video_track_ = video_track;` を実行するため、失敗時に更新すると次回の `SwitchCamera` が `video_track_ != nullptr` の分岐に入り、null の `video_sender_->SetTrack(...)` を呼んで SEGV する
  - `DoSwitchCamera` の戻り値を `bool` にして post したラムダから `SwitchCamera` へ成否を返すなど、失敗を伝播させる手段を決めて実装する。失敗時は `video_track_` を更新せず、次回の `SwitchCamera` が `video_track_ == nullptr` の経路から AddTrack を再試行できるようにする

## 完了条件

- `Sora::OnSetOffer` と `Sora::DoSwitchCamera` 内のすべての `RTCErrorOr` について `ok()` チェックとエラーハンドリングが行われている
- AddTrack 失敗時に `on_disconnect_` が呼ばれ、C# 側にエラー内容が伝わることを確認する
- 検査なしの `RTCErrorOr::value()` 呼び出しが排除されている
- `DoSwitchCamera` の AddTrack 失敗後に `SwitchCamera` を再度呼んでも、null の `video_sender_` 参照でクラッシュしない
- AddTrack の失敗経路を一時的に強制する (例: `AddTrack` の戻り値を一時的にエラーにする、`PeerConnection` を閉じた状態で `SwitchCamera` を呼ぶ) などで、クラッシュせず `on_disconnect_` が呼ばれることを確認する。このリポジトリには C++ の自動テストがないため、一時的な失敗注入またはコード上の経路確認でよい
- `CHANGES.md` の `## develop` に `[FIX] OnSetOffer / DoSwitchCamera で AddTrack の RTCErrorOr を検査するようにする` を追記する
