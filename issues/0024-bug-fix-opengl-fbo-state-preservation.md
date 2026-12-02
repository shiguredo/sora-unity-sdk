# OpenGL キャプチャで FBO 状態の保存/復元と完全性チェックを追加する

- Priority: High
- Created: 2026-08-27
- Branch: feature/fix-opengl-fbo-state-preservation
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`UnityCameraCapturer::OpenglImpl::Capture` は Unity 側の現在の FBO バインディングを保存せず、`glReadPixels` 後の復元もしない。加えて `glFramebufferTexture2D` の直後に `glCheckFramebufferStatus` による完全性チェックも行っていない。Unity の描画ターゲットが本キャプチャ用 FBO のまま残る恐れがあり、不完全な FBO からの読み出しが検出されないまま行われる恐れがある。

## 現状

`src/unity_camera_capturer_opengl.cpp` の `OpenglImpl::Capture` は次のように FBO をバインドする:

```cpp
glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
GL_ERRCHECK("glBindFramebuffer");

std::unique_ptr<uint8_t[]> buf(new uint8_t[width_ * height_ * 4]());

glReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, buf.get());
GL_ERRCHECK("glReadPixels");
```

同じ `Capture` の初期化ブロックにも `glBindFramebuffer(GL_FRAMEBUFFER, fbo_)` があり、こちらも Unity 側のバインディングを上書きしたまま後続の処理へ進む。

問題点:

- Bind 前に `glGetIntegerv(GL_FRAMEBUFFER_BINDING, ...)` で現在の FBO を保存していない
- 読み出し後に元の FBO に戻す `glBindFramebuffer(GL_FRAMEBUFFER, prev_fbo)` がない
- 初期化時に `glFramebufferTexture2D` の直後で `glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE` を確認していない

Unity 側の描画ターゲットが本キャプチャ用 FBO のまま残ると、直後のフレーム描画が本 FBO に書き込まれ、Unity 側の描画先 (バックバッファやカメラのレンダーテクスチャ) の内容が壊れる可能性がある。

`glCheckFramebufferStatus` を省いているため、不完全な FBO からの `glReadPixels` がどう振る舞うかは実装依存になる。OpenGL ES 3.0 と OpenGL の仕様では不完全な FBO からの `glReadPixels` は `GL_INVALID_FRAMEBUFFER_OPERATION` を発生させることになっているため、完全性を検出する実装では `GL_ERRCHECK` が `nullptr` を返してフレームを送信しない。一方、完全性を検出しない実装では読み出しが成功したように振る舞い、正しくない映像が Sora に送信される。なお `buf` は `new uint8_t[width_ * height_ * 4]()` でゼロ初期化されており、`glReadPixels` が失敗しても未初期化データが送信されることはない。

## 設計方針

- `Capture` の先頭、初期化ブロックの `glBindFramebuffer(GL_FRAMEBUFFER, fbo_)` より前に `glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo)` を実行し、Unity 側の現在の FBO バインディングを保存する
  - 初期化ブロックの bind より後で保存すると、初回 `Capture` では初期化ブロックが既に `fbo_` をバインドしているため `prev_fbo` が `fbo_` と等しくなり、Unity 側の FBO に戻らない。初期化ブロックより前に保存すること
  - `prev_fbo` は `glGetIntegerv` の引数型に合わせて `GLint` で保持し、`glBindFramebuffer` に渡すときに `GLuint` へキャストする (`fbo_` は `unsigned int`)
  - `glGetIntegerv` の GL エラーは `GL_ERRCHECK` で検査する。エラー時はまだバインドを変更していないため復元せずに `nullptr` を返す
- `Capture` の全リターンパスで `glBindFramebuffer(GL_FRAMEBUFFER, prev_fbo)` による復元を実行する
  - 対象は正常系、初期化ブロックの各 GL 呼び出し失敗、完全性チェック失敗、外側の `glBindFramebuffer` の失敗、`glReadPixels` の失敗のすべて
  - `glReadPixels` を実行したパスでは、`glReadPixels` の直後 (CPU 側の上下反転と I420 変換より前) に復元する
  - 初期化ブロックで失敗したパスでは、`fbo_` の破棄より前に復元する
  - `GL_ERRCHECK` マクロはエラー時に即 `return` するため、そのまま使うと復元より先に return する。外側の `glBindFramebuffer` と `glReadPixels` では `glGetError()` の結果を変数に保持し、復元を実行してからエラーを判定する (エラー時は `nullptr` を返し、正常時は変換処理を続ける。外側の bind が失敗した場合はバインドは `prev_fbo` のままなので復元は冗長だが、全パスで同じ処理にして漏れを防ぐ)
  - 復元呼び出しの後に `glGetError()` でエラーを確認し、エラーがあれば `RTC_LOG(LS_ERROR)` で記録する (未処理の GL エラーを次回 `Capture` の `GL_ERRCHECK` に持ち越さない)
  - 復元の失敗で読み出し済みのフレームは破棄しない (次回 `Capture` でも復元を試みる)
- 初期化ブロック内で `glFramebufferTexture2D` の直後に `glCheckFramebufferStatus(GL_FRAMEBUFFER)` を実行し、`GL_FRAMEBUFFER_COMPLETE` 以外の場合は次のように処理する
  - `RTC_LOG(LS_ERROR)` で戻り値の status を出力する (ログメッセージは英語)
  - `prev_fbo` へ復元してから `fbo_` を破棄し、`fbo_ = 0` を代入する (バインド中の FBO を破棄するとバインディングはデフォルトフレームバッファ 0 に戻るため、先に復元する。`fbo_ = 0` は 0018 で導入する「生きた FBO を持たない」不変条件に合わせる)
  - `initialized_` は false のまま残し、`nullptr` を返す (`initialized_ = true` は完全性チェックより後、0018 で移動する成功パスの最後に置く)
- 本 issue は issue 0018 (`issues/0018-bug-fix-opengl-initialized-flag-position.md`) を先に完了させた状態で着手する
  - 0018 の修正により `initialized_ = true` は成功パスの最後に移動しているため、完全性チェック失敗時は `initialized_` が false のまま残り、次回 `Capture` で再初期化を試みる
  - 0018 で追加する初期化失敗時の後処理 (`fbo_` の破棄と `fbo_ = 0`) に、破棄前の `prev_fbo` への復元を追加する
  - 0018 より先に本 issue を実装すると、初期化ブロック先頭の `initialized_ = true` により完全性チェック失敗後も再初期化されないため、順序を守る
- `glReadPixels` 失敗時の扱いは既存の `GL_ERRCHECK` の判定内容を維持する
  - GL エラー時は `nullptr` を返してフレームを送信しない (復元は return より前に実行する)
  - `buf` はゼロ初期化済みのため、仮にエラーを検出できなくても未初期化データが送信されることはない

## 完了条件

- OpenGL キャプチャで Unity 側の FBO バインディングが全リターンパス (正常系、初期化ブロックの失敗、完全性チェック失敗、`glReadPixels` の失敗) で復元される
  - 初回 `Capture` (初期化を伴う `Capture`) でも、初期化前の FBO バインディングに復元される
- FBO 完全性チェックが初期化時に行われ、不完全な場合は `fbo_` が破棄されて `fbo_ = 0` になり、次回 `Capture` で再初期化が試みられる
- 不完全な FBO に対して `glReadPixels` が実行されず、誤った映像が Sora に送信されない
- 不完全と判定した場合に status が `RTC_LOG(LS_ERROR)` で記録される
- Ubuntu / Android 実機で回帰動作確認する
  - Unity のカメラが `RenderTexture` に描画している状態で `Capture` を実行し、直後のフレーム描画が壊れないこと
  - `Capture` 前の FBO バインディングが 0 (デフォルトフレームバッファ) の場合と非 0 (レンダーテクスチャ) の場合の両方で、`Capture` 後に元の値に戻ること
- `CHANGES.md` の `## develop` に `[FIX] OpenGL キャプチャで FBO 状態の保存/復元と完全性チェックを追加する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
