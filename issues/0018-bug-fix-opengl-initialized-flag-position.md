# OpenGL キャプチャの initialized_ フラグ設定位置を修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-opengl-initialized-flag-position
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`UnityCameraCapturer::OpenglImpl::Capture` は `initialized_ = true` を初期化処理の先頭でセットしてから GL 呼び出しを実行するため、`glGenFramebuffers` が失敗すると `fbo_ = 0` (デフォルトフレームバッファ) のまま `initialized_` が true に残る。次回 Capture 以降は「Unity スクリーン全体をキャプチャして Sora に配信する」経路になり、情報漏えいの直接原因になる。`glBindFramebuffer` / `glFramebufferTexture2D` が失敗した場合も `initialized_` が true に残り、テクスチャが添付されていない FBO を以後使い続ける。単なる映像化けで済まない性質のため、正式リリース前に必ず修正する。

## 現状

`src/unity_camera_capturer_opengl.cpp` の `OpenglImpl::Capture` は次のように書かれている:

```cpp
webrtc::scoped_refptr<webrtc::I420Buffer>
UnityCameraCapturer::OpenglImpl::Capture() {
  if (!initialized_) {
    initialized_ = true;

    glGenFramebuffers(1, &fbo_);
    GL_ERRCHECK("glGenFramebuffers");

    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    GL_ERRCHECK("glBindFramebuffer");

    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           (GLuint)(intptr_t)camera_texture_, 0);
    GL_ERRCHECK("glFramebufferTexture2D");
  }

  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  ...
  glReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, buf.get());
```

`GL_ERRCHECK` マクロは GL エラー発生時に `nullptr` を return するが、その時点で `initialized_` は既に `true` にセット済み。次回 Capture では `if (!initialized_)` が false と評価されて初期化がスキップされる。`fbo_` の値は失敗した呼び出しによって異なる。

- `glGenFramebuffers` 自体が失敗した場合は `fbo_` が 0 のままで、`glBindFramebuffer(GL_FRAMEBUFFER, 0)` を実行することになる
- `glBindFramebuffer` / `glFramebufferTexture2D` が失敗した場合は `fbo_` が非 0 のままで、テクスチャが添付されていない FBO を以後使い続ける

前者の場合、OpenGL の仕様では `glBindFramebuffer(GL_FRAMEBUFFER, 0)` は「デフォルトフレームバッファ」(=画面) をバインドするため、続く `glReadPixels` が Unity のスクリーンバッファから直接読み出す。結果として意図せず Unity 全体の画面が Sora に配信されることになる。

## 設計方針

- `initialized_ = true` の代入位置を成功パスの最後尾に移動する
  - `glGenFramebuffers` / `glBindFramebuffer` / `glFramebufferTexture2D` がすべて成功してから `initialized_ = true` にする
  - 初期化失敗時は `initialized_` が false のまま残るため、次回 Capture で自動的に再初期化を試みる
- 初期化失敗時は `fbo_` を破棄して 0 に戻す
  - `glGenFramebuffers` が成功した後に `glBindFramebuffer` / `glFramebufferTexture2D` が失敗すると `fbo_` は非 0 のまま残る。この状態で再初期化すると `glGenFramebuffers` が新しい名前で `fbo_` を上書きし、旧 FBO が削除されないままリークする。Capture は毎フレーム呼ばれるため、失敗が続くとフレームごとに FBO を 1 個リークする
  - `GL_ERRCHECK` は `glGetError()` で判定するため、未処理の GL エラーが残っていると直前の呼び出しが成功していても失敗扱いになる。どのチェックで失敗しても `fbo_` が非 0 であり得るため、失敗時は `fbo_` の値を確認して破棄する
  - 破棄は `glDeleteFramebuffers(1, &fbo_)` で行う。`glDeleteFramebuffers` は変数の値を 0 にしないため、明示的に `fbo_ = 0` を代入する
  - バインド中の FBO を破棄するとバインディングはデフォルト FB に戻るが、失敗時は `nullptr` を返して `glReadPixels` を実行しないため、デフォルト FB からの読み出しは発生しない。FBO バインディングの保存/復元は issue 0024 の範囲とする
  - 既存の `GL_ERRCHECK` はエラー時に即 `return` するため破棄処理に到達しない。初期化ブロックのエラー処理は、エラーを検出したら破棄してから `nullptr` を返す共通の後処理にまとめる (例: エラーコードを保持して初期化ブロックの最後で判定する)
- 初期化ブロックの後、外側の `glBindFramebuffer(GL_FRAMEBUFFER, fbo_)` の直前に、`fbo_ == 0` を検知したら即 nullptr を返すガードを追加する
  - デフォルト FB へのフォールバックを絶対に許さない
  - 修正後は初期化失敗時に `nullptr` を返すため、このガードに到達する時点で `fbo_` は非 0 になる。将来 `fbo_` を破棄する経路が増えてもデフォルト FB に落ちないよう、不変条件をコード上で明示する
  - ガードは初期化ブロックの前に置かないこと (`fbo_` の初期値は 0 のため、初期化自体が実行されなくなる)

## 完了条件

- OpenGL キャプチャの初期化が失敗しても、次回以降に Unity スクリーン全体がキャプチャされない
- `fbo_ == 0` のまま `glBindFramebuffer(GL_FRAMEBUFFER, fbo_)` を実行する経路が存在しない
- 初期化失敗が続いても FBO がリークしない (`glGenFramebuffers` で生成した `fbo_` が失敗時に破棄され、`fbo_` が 0 に戻る)
- Ubuntu / Android の実機で意図的に GL エラーを誘発するテストシナリオを実行しても情報漏えいが発生しない
  - 例: `camera_texture_` に無効なテクスチャ ID を渡して `glFramebufferTexture2D` を `GL_INVALID_OPERATION` で失敗させ、`fbo_` が非 0 のまま残る経路を確認する
- `CHANGES.md` の `## develop` に `[FIX] OpenGL キャプチャの初期化失敗時にデフォルト FB がバインドされないよう修正する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
