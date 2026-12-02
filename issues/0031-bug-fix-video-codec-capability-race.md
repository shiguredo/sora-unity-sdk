# g_video_codec_capability の static グローバル状態をスレッドセーフにする

- Priority: High
- Created: 2026-08-27
- Branch: feature/fix-video-codec-capability-race
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`src/unity.cpp` の VideoCodecCapability 取得 API が本 SDK の非スレッドセーフなグローバル state に依存している経路を解消する。現状は 2 段階 API がグローバル変数を共有しており、複数 Sora インスタンスや複数スレッドから並行して呼ばれると data race (未定義動作) が起き、結果の混線や二重 free の可能性がある。

## 現状

`src/unity.cpp` に `static std::optional<sora::VideoCodecCapability> g_video_codec_capability;` がファイルスコープで置かれている。以下の 2 段階 API が同じグローバルを共有する。

- `sora_get_video_codec_capability_size`: capability を作成して `g_video_codec_capability` に代入し、JSON サイズを返す
- `sora_get_video_codec_capability`: `g_video_codec_capability` がセットされていれば config 引数を無視してグローバルから JSON を取り出して buf に書き、`reset()` する。無ければ config から再計算する

capability の計算は呼び出しごとにハードウェア系の context / session を生成する (利用できない環境では nullptr になる)。`src/converter.cpp` の `ConvertToVideoCodecCapabilityConfigWithSession` が `sora::CudaContext::CanCreate` / `Create` と `sora::AMFContext::CanCreate` / `Create` を呼び、sora-cpp-sdk `2026.2.1` の `src/sora_video_codec.cpp` の `GetVideoCodecCapability` が `USE_VPL_ENCODER` 有効時に `VplSession::Create()` を呼ぶ。これらは呼び出しローカルのオブジェクトで、`g_video_codec_capability` とは別物。

問題点:

- 両者の間に mutex が無く、`std::optional` と内部コンテナ (`std::vector`) への並行アクセスにロックがない
- 2 段階呼び出しのペアは C# 側 `Sora.GetVideoCodecCapability` (static メソッド) の `size` 呼び出しと `data` 呼び出しで構成される。別々の C ABI 呼び出しのため「A が size → B が size → A が data」と横取りされると、A は B の capability を受け取る (data 側はグローバルがあれば config を照合せず流用するため)
- `g_video_codec_capability` は Sora インスタンスと無関係なファイルスコープ static のため、複数 Sora インスタンスから叩かれるとサイズと本体が混ざる
- C# 側は static P/Invoke でスレッド制約が明示されておらず、任意スレッドから呼び得る

## 設計方針

- 2 段階 API (`sora_get_video_codec_capability_size` / `sora_get_video_codec_capability`) を廃止し、**1 コールで JSON サイズとデータの両方を返す新 API に統一する** (`src/unity.cpp` の実装と `src/unity.h` の宣言を更新する)
  - 新 API は capability を 1 回計算し、戻り値で JSON サイズを返し、バッファが十分なら buf に書き込む。例: `int sora_get_video_codec_capability(const char* config, void* buf, int size)`
  - グローバル `g_video_codec_capability` 自体を廃止する。各呼び出しがローカルに計算して返すため、本 SDK のグローバル state が無くなり、スレッド・Sora インスタンス間の race と 2 段階ペアの横取りが構造的に起きない
  - mutex 案は採用しない。2 段階呼び出しは呼び出しごとの lock ではペアの横取りを防げず、「並行して呼ばれても正しい結果が返る」という完了条件を満たせないため
- 本 issue の対象は本 SDK が持つグローバル state (`g_video_codec_capability`) だけとする。sora-cpp-sdk 側にはプロセスグローバルな状態が残る (`AMFContext` が呼ぶ `g_AMFFactory` の `Init` / `Terminate`、`CudaContext::CanCreate` が触る `dyn::DynModule::Instance()` の `modules_`)。これらは `Sora::DoConnect` の経路でも触られる sora-cpp-sdk 側の既存の問題で、本 issue では変更しない
- C# 側 `Sora.GetVideoCodecCapability` と P/Invoke 宣言 (`SoraUnitySdkExamples/Assets/SoraUnitySdk/Sora.cs`) を新 API に合わせて置き換える
  - 十分な初期バッファ (例: 64 KB) で 1 回呼び、戻り値がバッファサイズを超えていたら再確保して呼び直す
  - 戻り値のサイズ分だけ UTF-8 デコードして JSON を復元する (`Encoding.UTF8.GetString(buf, 0, size)`)。64 KB のバッファ全体をデコードすると JSON の後ろに 0 埋めが残る
  - 呼び直しでは capability の再計算が発生するが、`g_video_codec_capability` に依存しないため、並行呼び出し間で結果が混ざらない
- 再利用される `sora_video_codec_preference_*` 系 (has_implementation / merge など) は既に引数渡しでグローバル未使用のため変更しない

## 完了条件

- 2 段階 API と `g_video_codec_capability` が廃止され、1 コールでサイズとデータを返す新 API に置き換わっている
- 複数スレッド、複数 Sora インスタンスから並行して呼ばれても、`g_video_codec_capability` に起因する data race が無く、各呼び出しが自分の config に対する正しい結果を返す (sora-cpp-sdk 側のプロセスグローバルは対象外)
- C# 側 `Sora.GetVideoCodecCapability` が新 API を使い、正しく JSON を復元できる
- `CHANGES.md` の `## develop` に `[FIX]` を追記する
