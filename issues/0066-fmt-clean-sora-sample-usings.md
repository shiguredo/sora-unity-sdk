# SoraSample.cs の未使用 using とコメントアウトサンプルを整理する

- Priority: Low
- Created: 2026-08-27
- Branch: fmt/clean-sora-sample-usings
- Polished: 2026-12-03

## 目的

`SoraUnitySdkExamples/Assets/SoraSample.cs` に残っている未使用 using 宣言と `OnCapturerFrame` のサンプルコメントアウトを整理する。

## 現状

`SoraSample.cs` の using 宣言のうち以下は使われていない。

- `using System.Runtime.InteropServices;` — `Marshal.Copy` などはコメントアウトブロック内でしか登場しない
- `using Unity.Collections.LowLevel.Unsafe;` — `UnsafeUtility` は参照されておらず、`NativeArray<float>` は `Unity.Collections.NativeArray<float>` と完全修飾で書かれている
- `using System.IO;` — `System.IO.File.Exists` / `System.IO.File.ReadAllText` はいずれも完全修飾で呼ばれている

`OnCapturerFrame` のサンプルコードは 18 行にわたってコメントアウトされたまま残っている（コメント行 15 行と空行 3 行）。実行されないサンプルコードを掲載し続けているのは「Don't live with broken windows」に反する。

コメントアウト塊が参照している `SoraConf.VideoFrame.video_frame_buffer` と `SoraConf.VideoFrameBuffer` の `type` / `width` / `height` / `i420_*` は `proto/sora_conf.proto` に現存しており、`Sora.cs` の `OnCapturerFrame` は `Action<SoraConf.VideoFrame>` のままである。つまりコメントアウト塊は API として誤りではなく、単に実行されていないだけである。

## 設計方針

- 上記の未使用 using 3 件を削除する
- `OnCapturerFrame` のコメントアウト塊 18 行は削除する。`Marshal.Copy` による I420 コピー例も同時に消えるため、`using System.Runtime.InteropServices;` の削除と矛盾しない
  - コメントアウト塊のコードは現行 API と一致しているため、API の追随を目的とした書き直しは不要である。コールバックの仕様（縮小前のフレームであること、別スレッドから呼ばれること、ポインタの寿命、Android 非対応）は `Sora.cs` の `OnCapturerFrame` の remarks と、代入直前のコメントに既に書かれているため、コメントアウト塊を削除しても情報は失われない
  - ログを出すミニマルサンプルに書き換える案は採らない。`OnCapturerFrame` はキャプチャフレームごとに呼ばれるため、`Debug.LogFormat` を生かすと毎フレームのログ出力が増え、「挙動変更は無い」が崩れる
- `OnCapturerFrame` の代入自体は残す。代入を削除すると `sora_set_on_capturer_frame` が呼ばれなくなり（native 側のコールバックは null のまま）、サンプル実行時にコールバック経路が呼ばれなくなるため、挙動変更になってしまう
- 代入の中身は次の空実装にし、フレームの中身を使わないことと参照先を日本語コメントで明示する

```csharp
        // カメラデバイスから取得したフレーム情報を受け取るコールバック。
        // これは別スレッドからやってくるので注意すること。
        // また、このコールバックの範囲外ではポインタは無効になるので必要に応じてデータをコピーして利用すること。
        sora.OnCapturerFrame = (frame) =>
        {
            // サンプルではコールバックが呼ばれることだけ確認し、フレームの中身は使わない。
            // フレームの情報は frame.video_frame_buffer から取得できる。
        };
```

- 挙動変更は無い（未使用 using とコメントアウトの削除のみ）

## 完了条件

- `SoraSample.cs` の using 宣言から未使用の 3 件が消えている
- `OnCapturerFrame` 周辺のサンプルコメントアウトが消え、代入が上記の空実装になっている
- Unity Editor で `SoraUnitySdkExamples` を開いてコンパイルエラーが出ない（`build.yml` は `run.py build` で C++ のみをビルドし、Unity プロジェクトの C# はビルドしないため、C# のコンパイル確認は Unity Editor で行う）
- サンプルシーンでの接続・切断・映像と音声の送受信に回帰が無い
