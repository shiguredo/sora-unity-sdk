# Sora C++ SDK の worker_thread 削除に追随する

- Created: 2026-09-15
- Completed: 2026-12-09
- Branch: feature/update-follow-worker-thread-removal
- Polished: 2026-12-03

## 目的

libwebrtc の issue 558821261「Deprecate and remove PeerConnectionFactoryDependencies::worker_thread」で `PeerConnectionFactoryDependencies::worker_thread` が廃止される。sora-cpp-sdk は 2026.3.0-canary.7 以降で専用 worker thread の生成をやめて network thread を使う変更 (方針1) を実施し、2026.3.0-canary.13 で libwebrtc を m159.8154.0.0 に上げて `PeerConnectionFactoryDependencies::worker_thread` を設定する処理を削除した (方針2)。`SoraClientContext::worker_thread()` は削除されず、network thread を返すエイリアスとして残っている。

Sora Unity SDK は sora-cpp-sdk の `SoraClientContext` をプリビルドまたはソースビルドで取り込み、`configure_dependencies` で `dependencies.worker_thread` を参照している。2026.3.0-canary.13 では `PeerConnectionFactoryDependencies::worker_thread` が削除されるため、この参照はビルドエラーになる。本 issue では sora-cpp-sdk の変更に追随し、Sora Unity SDK から worker_thread への参照を無くす。

## 現状

- worker thread は独自に生成しておらず、sora-cpp-sdk の `SoraClientContext` から借りている
- `src/sora.cpp` の `sora::SoraClientContextConfig::configure_dependencies` に設定するラムダ内で `dependencies.worker_thread` を 5 箇所で使っている
  - worker thread 上の JNIEnv の取得 (`sora::GetJNIEnv`)
  - Android の application context の取得 (`sora_unity_sdk::GetAndroidApplicationContext`)
  - `Sora::CreateADM` への受け渡し
  - `dependencies.adm` の設定
  - `DeleteLocalRef` によるローカル参照の解放
- `sora_context_->worker_thread()` を 2 箇所 (`Sora::SetSpeakerVolume` / `Sora::SetMicrophoneVolume`) で使い、ADM の音量設定を worker thread 上で実行している
- `src/sora.h` の `Sora::CreateADM` は `webrtc::Thread*` の引数 (`worker_thread`) を取り、ADM と `UnityAudioDevice` の生成をそのスレッド上で実行している
- `DEPS` は `SORA_CPP_SDK_VERSION=2026.2.1` / `WEBRTC_BUILD_VERSION=m150.7871.3.1` を指している

## 前提条件

- sora-cpp-sdk の `dependencies.worker_thread` を設定しない変更を含むバージョンがリリースされていること
  - 2026.3.0-canary.13 (2026-11-30 リリース) が該当する
  - 2026.3.0-canary.13 は libwebrtc を m159.8154.0.0 に上げ、`PeerConnectionFactoryDependencies::worker_thread` が削除されている
  - `SoraClientContext::worker_thread()` は削除されず、network thread を返すエイリアスとして残っている
- 2026.3.0-canary.13 は Windows のビルドを clang-cl + libc++ に変更しており、sora-cpp-sdk の変更履歴に「Windows 向けのアプリケーションも clang-cl + libc++ でビルドする必要がある」と記載されている。Sora Unity SDK の Windows ビルドも clang-cl + libc++ に切り替える必要がある
- 本 issue では `DEPS` の `SORA_CPP_SDK_VERSION` を 2026.3.0-canary.13 に、`WEBRTC_BUILD_VERSION` を m159.8154.0.0 に更新する
  - 2026.3.0 の安定版がリリースされた場合は、そのバージョンに読み替える

## 設計方針

- `DEPS` の更新を先に行い、worker thread と network thread が同一スレッドになるバージョンでコードを変更する
- `dependencies.worker_thread` の参照を `dependencies.network_thread` に置き換える
- `sora_context_->worker_thread()` の呼び出しを network thread のアクセサ (`SoraClientContext::network_thread()`) に置き換える
- `src/sora.h` の `Sora::CreateADM` が取る `webrtc::Thread*` の引数を network thread に置き換え、引数名を `network_thread` にする
- worker thread 上で行っていた ADM と `UnityAudioDevice` の生成・アクセスは network thread 上で行う
- `src/sora.cpp` 内の `worker_env` / `worker_context` などの変数名も network thread に合わせて `network_env` / `network_context` に変更する
- `DEPS` の `SORA_CPP_SDK_VERSION` を 2026.3.0-canary.13 に、`WEBRTC_BUILD_VERSION` を m159.8154.0.0 に更新する
- 2026.3.0-canary.13 の Windows 向け clang-cl + libc++ 変更に合わせ、Windows ビルドを clang-cl + libc++ に切り替える
  - `run.py` の Windows ビルドで、webrtc-build 同梱の clang-cl と libc++ を使うようにする
  - `run.py` の LLVM インストール条件を見直し、Windows でも webrtc-build 同梱の LLVM を取得する
  - `buildbase.py` に Windows 向けの clang-cl / libc++ の CMake 引数生成とビルドツール導入の処理を追加する (sora-cpp-sdk の `get_windows_clang_cmake_args` / `install_windows_build_tools` 相当)
  - `CMakeLists.txt` の Windows 設定を clang-cl + libc++ に合わせる
- `CHANGES.md` の `## develop` に変更内容を追記する

## 完了条件

- `src/` に `worker_thread` という識別子 (`dependencies.worker_thread` / `SoraClientContext::worker_thread()` / `Sora::CreateADM` の引数名) が残っていないこと
- `DEPS` の `SORA_CPP_SDK_VERSION` が 2026.3.0-canary.13（2026.3.0 の安定版を使う場合はそのバージョン）、`WEBRTC_BUILD_VERSION` がそのバージョンに対応する値になっていること
- GitHub Actions の `build.yml` の全ターゲット (windows_x86_64 / macos_arm64 / ios / ubuntu-22.04_x86_64 / ubuntu-24.04_x86_64 / android) でビルドが成功すること
- 各プラットフォームで Sora に実接続して動作確認できていること
  - Windows / macOS / Ubuntu 24.04 は SoraUnitySdkExamples で sendrecv 接続、音声送受信、`SetSpeakerVolume` / `SetMicrophoneVolume` を確認する
  - Android / iOS は実機で sendrecv 接続、音声送受信、`SetSpeakerVolume` / `SetMicrophoneVolume` を確認する
- `CHANGES.md` の `## develop` に変更内容を追記していること

## 解決方法

- `DEPS` を `SORA_CPP_SDK_VERSION=2026.3.0-canary.13`、`WEBRTC_BUILD_VERSION=m159.8154.0.0` に更新した
  - Windows ビルド用に `NINJA_VERSION` と `VSWHERE_VERSION` を追加した
- `src/sora.cpp` / `src/sora.h` の worker thread 参照を network thread に置き換えた
  - `dependencies.worker_thread` を `dependencies.network_thread` に変更した
  - `SoraClientContext::worker_thread()` の呼び出しを `network_thread()` に変更した
  - `Sora::CreateADM` の引数と `worker_env` / `worker_context` を network thread に合わせて変更した
- Windows ビルドを clang-cl + libc++ + Ninja に変更した
  - `run.py` で Windows でも LLVM を取得するようにした
  - `buildbase.py` に `install_windows_build_tools` / `setup_visual_studio_env` / `get_windows_clang_cmake_args` を追加した
  - `CMakeLists.txt` で libc++ のインクルードディレクトリと `/clang:-nostdinc++` を指定した
  - Windows の DLL の出力先を `_build/<platform>/<config>/sora_unity_sdk` 直下に変更した
  - 日本語 Windows では `cmd` の `set` 出力がコンソールのコードページになるため、`cmd /u` で UTF-16LE として取得するようにした
- Android ビルドで Chromium clang に不足する compiler-rt builtins を NDK からコピーするようにした (`install_android_clang_builtins`)
- `CHANGES.md` の `## develop` に変更内容を追記した

検証:

- GitHub Actions の全ターゲットが成功した (run 48249304204)
- Windows 実機でビルドし、Unity サンプルから Sora に接続して音声送信を確認した
  - 既定の録音デバイスが Webcam internal mic になっている場合に音声が送られない事象は、`audioRecordingDevice` で使用するデバイスを明示することで解決できる。SDK の録音経路の問題ではない
  - `SetSpeakerVolume` / `SetMicrophoneVolume` は `not available` を返すことを確認した
- macOS 実機で sendrecv 接続、音声送受信を確認した
  - `SetSpeakerVolume` は音量変化を確認した
  - `SetMicrophoneVolume` は成功ログ (`Succeeded to set microphone volume`) を確認した。聞こえ方の差は AGC により判別しにくい
- Windows 11 / macOS 27.2.1 の実機動作確認済み
  - Ubuntu 24.04 / Android / iOS の実機確認は未確認

補足:

- Windows のローカルビルドでは、PATH 上の `python3` が実体の Python を指している必要がある
  - Microsoft Store の `python3` エイリアスは実行時に終了コード 9009 を返す
- Windows の音量操作は WebRTC の Windows Core Audio ADM が未実装 (`SpeakerVolumeIsAvailable` / `MicrophoneVolumeIsAvailable` が常に false) のため、SDK からは `not available` となる
  - 0093 の変更に起因するものではない
