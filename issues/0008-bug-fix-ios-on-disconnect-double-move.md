# iOS Connect 経路で on_disconnect が二重ムーブされ空 function 化する問題を修正する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-ios-on-disconnect-double-move
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

iOS で `Sora::Connect` を呼び出した際、エラー分岐で `on_disconnect` を呼び出すと `std::bad_function_call` でクラッシュする致命バグを修正する。iOS の主要な接続経路 (`sendonly` / `sendrecv` かつ `unity_audio_input = false`) で発火する経路であり、正式リリース前に必ず潰す必要がある。

## 現状

`src/sora.cpp` の `Sora::Connect` の iOS 分岐で、`IosAudioInit` のコールバック lambda に `on_disconnect` を init capture でムーブしている:

```cpp
IosAudioInit(
    [this, on_disconnect = std::move(on_disconnect)](std::string error) {
      if (!error.empty()) {
        on_disconnect((int)sora_conf::ErrorCode::INTERNAL_ERROR,
                      "Failed to IosAudioInit: error=" + error);
      }
      ios_audio_initializing = false;
    });
```

その直後、同じ `on_disconnect` を再度ムーブして `DoConnect` に渡している:

```cpp
DoConnect(cc, std::move(on_disconnect));
```

C++ の init capture (`on_disconnect = std::move(on_disconnect)`) は外側の `on_disconnect` を moved-from 状態にする。`std::function` の move 後の状態は規格上「有効だが値は未規定」であり、空関数になることは保証されていない。ただし libc++ (iOS) と libstdc++ の実装では moved-from の `std::function` は空関数になるため、このコードでは `DoConnect` に空関数が渡る。

`DoConnect` 内でエラー分岐 (`role` 未対応 / `signaling_url` 空 等) に入ると `on_disconnect((int)sora_conf::ErrorCode::INVALID_PARAMETER, ...)` を呼び出すため、空関数呼び出しで `std::bad_function_call` 例外が送出されプロセスがクラッシュする。

さらに、この分岐で使用している `static bool ios_audio_initializing` はプロセス全域の共有状態で `std::atomic` でもなく、複数の `Sora` インスタンスが並列に `Connect` を呼び出すと read-modify-write の race も発生する。`IosAudioInit` のコールバックは `this` を捕捉した `on_disconnect` を保持し、libwebrtc の `RTCAudioSession::initializeInput:` の完了通知はメインキューに非同期で配送されるため、Sora の破棄後にコールバックが到着すると `on_disconnect` が破棄済みの `this` を参照して use-after-free になる。

`IosAudioInit` の完了通知は、libwebrtc の `RTCAudioSession::initializeInput:` が ADM の入力初期化を実行した後にメインキューへ配送される。ADM は `Sora::DoConnect` 内の `SoraClientContext::Create` で作られるため、`DoConnect` より前に `IosAudioInit` の完了を待つことはできない。

## 設計方針

- `Sora::Connect` の iOS 分岐は現行どおり、`IosAudioInit` を呼んだ直後に `DoConnect` を同期呼び出す
  - `IosAudioInit` の完了を待ってから `DoConnect` を呼ぶ同期化は行わない
  - `IosAudioInit` の完了通知は libwebrtc の `RTCAudioSession::initializeInput:` から `dispatch_async(dispatch_get_main_queue(), ...)` でメインキューに配送される。Unity のスクリプトはメインスレッドで動くため、`Sora::Connect` の呼び出しスレッド (Unity スレッド) で `std::future::wait()` するとメインキューが実行されずデッドロックする
  - さらに、`initializeInput:` の完了は ADM の入力初期化 (`AudioDeviceIOS::RegisterInputInitializer` → `InitializeAudioInput`) が実行された後にしか通知されず、その ADM は `DoConnect` 内の `SoraClientContext::Create` で作られる。`DoConnect` の前に完了を待つと ADM が作られず完了通知も来ない
  - `IosAudioInit` を呼ぶことで入力初期化の要求は signaling 開始前に RTCAudioSession へ登録されるため、signaling が入力初期化より先に始まっても録音開始時には入力初期化が完了する
- `on_disconnect` を `std::shared_ptr<std::atomic<bool>>` の通知済みフラグで 1 回だけ呼ぶラッパーに包み、`DoConnect` に渡すラッパーは 1 回だけムーブする。`IosAudioInit` のコールバックには同じラッパーのコピーを渡す
  - `std::function` はコピー可能なので、コピーを渡しても二重ムーブにはならない
  - コピーは `DoConnect` へムーブした後も有効で、コールバックからエラーを通知できる
  - `IosAudioInit` の完了は非同期に到着するため、`DoConnect` のエラー通知の後に `IosAudioInit` のエラー通知が来ることがある。`exchange(true)` で最初の 1 回だけ通知する
- `IosAudioInit` のコールバックは `this` を直接捕捉せず、`std::weak_ptr<Sora>` (`weak_from_this()`) とラッパーのコピーを捕捉する
  - コールバックはメインキューに非同期で配送されるため、Sora の破棄後に到着し得る。`weak_ptr` を `lock()` して Sora の生存を確認してからラッパーを呼ぶ
  - `std::shared_ptr<Sora>` を捕捉すると、Sora → ADM → RTCAudioSession の完了ハンドラ → Sora の参照サイクルになり、Sora が破棄されずリークするため `weak_ptr` を使う
- 初期化中の 2 回目以降の `Connect` は現行どおり `IosAudioInit` をスキップして `DoConnect` を即時呼ぶ
- `Sora::Connect` 内の `static bool ios_audio_initializing` を `static std::atomic<bool>` にし、`exchange(true)` で 1 スレッドだけが `IosAudioInit` を実行することを保証する
  - 単純な `if (!flag) { flag = true; ... }` では check-then-act の競合が残るため、`exchange` を使う
  - 完了時は `store(false)` する。コールバックが呼ばれた場合は Sora の生存確認より前にリセットし、Sora が破棄済みでもフラグを戻す

## 完了条件

- iOS で `Connect` を呼び出し、`signaling_url` を空にするなど `on_disconnect` を発火させるエラー経路で `std::bad_function_call` が発生しないことを確認する (C# API の `Role` は `sendonly` / `recvonly` / `sendrecv` にしかマップされないため、`role` の不正値では再現できない)
- `Sora::Connect` が `IosAudioInit` の完了を待たずに `DoConnect` を同期実行し、デッドロックしないことを確認する
- `IosAudioInit` の完了コールバックが `this` を直接捕捉せず、`std::weak_ptr<Sora>` とラッパーのコピーを捕捉することをコードレベルで確認する
- `IosAudioInit` のエラーと `DoConnect` のエラーで `on_disconnect` が 2 回呼ばれないことをコードレベルで確認する
- 複数 Sora インスタンスの並列 `Connect` で `ios_audio_initializing` の書き換え競合が発生しないことをコードレベルで保証する (`std::atomic<bool>` の `exchange` 化)
- iOS 実機で `sendonly` / `sendrecv` の主要接続経路 (`unity_audio_input = false`) の疎通確認が取れている
- `CHANGES.md` の `## develop` に `[FIX] iOS Connect 経路の on_disconnect 二重ムーブによるクラッシュを修正する` を追記する
