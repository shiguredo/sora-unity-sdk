# libwebrtc を m160 に上げる

- Created: 2026-12-08
- Completed: 2026-12-11
- Branch: feature/update-libwebrtc-m160
- Polished: 2026-12-08

## 目的

webrtc-build が 2026-12-07 に [m160.8195.0.1](https://github.com/shiguredo-webrtc-build/webrtc-build/releases/tag/m160.8195.0.1) をリリースしたため、Sora Unity SDK が利用する libwebrtc を m150.7871.3.1 から m160.8195.0.1 に更新する。m160.8195.0.1 は m160.8195.0.0 にあった Apple Video Toolbox の H.265 エンコーダーがエンコード結果バッファを所有しない問題を修正しており、macOS と iOS の H.265 送信に必要な修正を含む。m160 では `webrtc::LogMessage` のログ初期化用 static メソッドが削除されているため、`src/unity_context.cpp` のログ初期化を `webrtc::InitializeLogging()` に移行する。

## 現状

- `DEPS` は `SORA_CPP_SDK_VERSION=2026.2.1`、`WEBRTC_BUILD_VERSION=m150.7871.3.1` を指しており、2026.2.1 が利用する libwebrtc は m150.7871.3.1 である
- Sora Unity SDK は `run.py` の `install_webrtc` で webrtc-build のプリビルドパッケージを直接取得し、sora-cpp-sdk のプリビルドパッケージ (`libsora.a`) とは別にリンクする。`WEBRTC_BUILD_VERSION` は sora-cpp-sdk が利用する libwebrtc と一致させる必要がある
- m160.8195.0.1 に対応する sora-cpp-sdk の変更は shiguredo/sora-cpp-sdk#413 で進行中で、2026-12-08 時点では未マージのため対応リリースは存在しない
- Sora C++ SDK の worker thread 削除への追随は `issues/0093-update-follow-worker-thread-removal.md` で扱っており、2026-12-08 時点では未対応
- m160 の変更点は次のとおり (webrtc-build の CHANGES.md と libwebrtc のヘッダーより)
  - `webrtc::PeerConnectionFactory::worker_thread()` が削除され、`network_thread()` に置き換わった
  - `RTCCallbackLogger` が削除され、`RTCLoggingConfig` に置き換わった
  - `webrtc::LogMessage::LogToDebug()` / `webrtc::LogMessage::LogTimestamps()` / `webrtc::LogMessage::LogThreads()` が削除され、`webrtc::InitializeLogging(webrtc::LoggingConfig)` に置き換わった
  - Apple 向けビルドはシステムの libc++abi を使うため、`macos_arm64` / `ios` / `ios_sdk` のビルド対象から libc++abi が外れた
  - Apple Video Toolbox の H.265 エンコーダーで、エンコード結果バッファの所有権を `NSData` に渡すよう修正された (m160.8195.0.1)
- `src/unity_context.cpp` の `UnityContext::Init` は削除された static メソッドを次のとおり使っている
  - Windows / macOS / Ubuntu は `LogToDebug(LS_NONE)` で debug 出力を止め、`LogTimestamps()` と `LogThreads()` を有効にしたうえで、`FileRotatingLogSink` を `AddLogToStream(LS_INFO)` で追加している
  - Android / iOS は `LogToDebug(LS_INFO)` で、`LogTimestamps()` と `LogThreads()` を有効にしている
  - `UnityContext::Shutdown` は `RemoveLogToStream` で `FileRotatingLogSink` を解除している
- `UnityPluginLoad` / `UnityPluginUnload` は Unity のドメインリロードなどで複数回呼ばれ得る。`webrtc::InitializeLogging()` は設定を適用できるのは 1 回だけで、2 回目以降の呼び出しは false を返す
- `webrtc::LogMessage::AddLogToStream()` / `RemoveLogToStream()` は m160 でも残っているが deprecated になっている。`LoggingConfig::AddSink()` で追加した sink は削除できない
- `src/` は `PeerConnectionFactory::worker_thread()` と `RTCCallbackLogger` を直接参照していない。`src/sora.cpp` の `dependencies.worker_thread` は 0093 で対応する
- `src/` が利用する libwebrtc のヘッダーは m160 に存在することを確認済み

## 前提条件

- `issues/0093-update-follow-worker-thread-removal.md` が完了していること
  - 0093 で `dependencies.worker_thread` の参照を削除する。m160 でも `PeerConnectionFactoryDependencies` に `worker_thread` は無いため、参照が残っているとビルドできない
  - 0093 を経ずに本 issue へ着手する場合は、0093 のコード変更を先に取り込むこと
- m160.8195.0.1 に対応した Sora C++ SDK のリリースが存在すること
  - shiguredo/sora-cpp-sdk#413 の対応リリースを着手時点で確認する

## 設計方針

- `DEPS` の `SORA_CPP_SDK_VERSION` を m160.8195.0.1 に対応した Sora C++ SDK のリリースに、`WEBRTC_BUILD_VERSION` を `m160.8195.0.1` に更新する
- `src/unity_context.cpp` の `UnityContext::Init` を `webrtc::InitializeLogging(webrtc::LoggingConfig)` に移行する
  - Windows / macOS / Ubuntu は `debug_severity` を `LS_NONE` にして debug 出力を止め、`log_timestamp` と `log_thread` を有効にする
  - Android / iOS は `debug_severity` を `LS_INFO` にして、`log_timestamp` と `log_thread` を有効にする
  - `webrtc::InitializeLogging()` は `std::once_flag` などでプロセスあたり 1 回だけ呼び、2 回目以降の `UnityPluginLoad` では呼ばない
  - `FileRotatingLogSink` は Unity のプラグインロード / アンロードに合わせて追加・解除する必要があるため、`LoggingConfig::AddSink()` ではなく `LogMessage::AddLogToStream()` / `RemoveLogToStream()` を引き続き使う。sink を `LoggingConfig` に持たせてプロセス生存期間保持すると、プラグインアンロード後に sink のコードが残るおそれがあるため採らない
- Apple の libc++abi は、Unity の iOS ビルドで `OTHER_LDFLAGS` に `-lc++abi` を追加する必要があった。`SoraUnitySdkPostProcessor.cs` で追加する。`CMakeLists.txt` の変更は不要だった
- m160 で削除・変更された API を `src/` が利用していないか確認し、ビルドエラーがあれば修正する
- `CHANGES.md` の `## develop` に libwebrtc を m160.8195.0.1 に上げる旨と、ログ初期化を `InitializeLogging()` に移行したことを追記する

## 完了条件

- `DEPS` の `WEBRTC_BUILD_VERSION` が `m160.8195.0.1`、`SORA_CPP_SDK_VERSION` が m160.8195.0.1 に対応した Sora C++ SDK のリリースになっている
- GitHub Actions の `build.yml` の全ターゲット (windows_x86_64 / macos_arm64 / ios / ubuntu-22.04_x86_64 / ubuntu-24.04_x86_64 / android) でビルドが成功する
- Windows / macOS / Ubuntu 24.04 で `webrtc_logs_*` が出力され、ログにタイムスタンプとスレッド ID が含まれる
- SoraUnitySdkExamples を各プラットフォーム (Windows / macOS / Ubuntu 24.04 / iOS 実機 / Android 実機) で実行し、Sora サーバーへの接続・送受信・切断が正常に動作する
- macOS arm64 で H.265 の sendrecv が動作する
  - m160.8195.0.1 の Apple Video Toolbox H.265 エンコーダー修正の確認を兼ねる
- `CHANGES.md` の `## develop` に libwebrtc の更新とログ初期化の移行が追記されている

## 解決方法

- `DEPS` の `SORA_CPP_SDK_VERSION` を `2026.3.0-canary.14` に、`WEBRTC_BUILD_VERSION` を `m160.8195.0.1` に更新した
- `src/unity_context.cpp` のログ初期化を `webrtc::InitializeLogging(webrtc::LoggingConfig)` に移行した
  - `InitializeWebRtcLogging()` を追加し、`std::once_flag` と `std::call_once` でプロセスあたり 1 回だけ実行する
  - デスクトップ (Windows / macOS / Ubuntu) は `debug_severity` を `LS_NONE`、モバイル (Android / iOS) は `LS_INFO` にし、`log_timestamp` と `log_thread` を有効にした
  - `UnityContext::Shutdown` に `log_sink_` の null ガードを追加した
  - 削除された `LogToDebug()` / `LogTimestamps()` / `LogThreads()` を削除した
- `src/unity_context.h` に `InitializeWebRtcLogging()` を宣言した
- `src/android_helper/jni_onload.cc` の `JNI_OnLoad` の先頭で `InitializeWebRtcLogging()` を呼び、最初のログより前に初期化するようにした
- `SoraUnitySdkPostProcessor.cs` の `OTHER_LDFLAGS` に `-lc++abi` を追加し、iOS の Unity ビルドで libc++abi をリンクするようにした
- `CHANGES.md` の `## develop` に次の内容を追記した
  - Sora C++ SDK を `2026.3.0-canary.14` に更新した
  - libwebrtc を `m160.8195.0.1` に更新した
  - Apple Video Toolbox の H.265 エンコーダーの修正を取り込んだ
  - ログ初期化を `webrtc::InitializeLogging()` に移行し、`LogToDebug()` / `LogTimestamps()` / `LogThreads()` を削除した
  - Android の `JNI_OnLoad` の先頭でログを初期化するようにした
  - iOS の Unity ビルドで `-lc++abi` をリンクするようにした

### 確認結果

- macOS arm64: `Log initialized` を確認し、H.265 の sendrecv が動作した
- iOS: 実機で接続・送受信・切断を確認し、`-lc++abi` のリンクに成功した
- Windows: `multi_sendrecv` で接続・送受信・切断を確認した
- Android: 実機で接続・送受信・切断を確認した
- Ubuntu 24.04: `webrtc_logs_*` に `[000:000][tid] (unity_context.cpp:176): Log initialized`、`Sora::Connect`、`Sora object destroy` を確認した。`OnDisconnect` の `CLOSE_FAILED` / `wscode=1000` は正常終了
- GitHub Actions の全 6 ターゲット (windows_x86_64 / macos_arm64 / ios / ubuntu-22.04_x86_64 / ubuntu-24.04_x86_64 / android) が成功した

### 残課題

- `run.py` の iOS ビルド修正 (`CMAKE_OSX_SYSROOT` / `CMAKE_OSX_ARCHITECTURES`) は別 issue で扱う
- `buildbase.py` の Windows 向け修正は別 issue で扱う
- ログ sink の UAF は `0098` で扱う
