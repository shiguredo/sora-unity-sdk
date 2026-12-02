# jni_onload.cc の JNI_OnUnLoad タイポを JNI 仕様通りに修正する

- Priority: High
- Created: 2026-08-27
- Branch: feature/fix-jni-onunload-typo
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`src/android_helper/jni_onload.cc` に定義されている `JNI_OnUnLoad` は JNI 仕様の綴りと異なる（`L` が大文字）。JNI 仕様（Invocation API の Library and Version Management）は VM が `JNI_OnUnload`（末尾 `l` 小文字）を検索して呼び出すことを定めており、現状のシンボルは呼ばれず、`CleanupSSL()` を含む後始末が実行されない。仕様通りの綴りに修正する。

## 現状

`src/android_helper/jni_onload.cc` は `extern "C" void JNIEXPORT JNICALL JNI_OnUnLoad(JavaVM* jvm, void* reserved)` を export している。JNI 仕様（Invocation API の Library and Version Management）は `JNI_OnUnload`（末尾 `l` 小文字）を要求する。

- C リンケージのため大文字小文字が有意
- Android の ART は .so のアンロード時に `JNI_OnUnload` というシンボル名で検索して呼び出す（`runtime/jni/java_vm_ext.cc` の `UnloadLibraries` が `FindSymbol("JNI_OnUnload", ...)` を呼ぶ）ため、現在のシンボルは発見されない
- 結果として `CleanupSSL()` を含む後始末は呼ばれない
- JNI 仕様では、ネイティブライブラリを保持するクラスローダーが GC されたときに `JNI_OnUnload` が呼ばれる。Android の通常のアプリケーションプロセスでは .so のアンロードはまれで実害の再現は容易ではないが、JNI 仕様に反しており修正する
- 上流 libwebrtc の `sdk/android/src/jni/jni_onload.cc`（WebRTC リポジトリのルートからの相対パス）にも同じ typo があり（WebRTC リポジトリの main ブランチで確認）、コピー起因の潜在バグである

## 設計方針

- `JNI_OnUnLoad` を `JNI_OnUnload` に置き換える（関数定義と、関数内のログメッセージ `"JNI_OnUnLoad"` の両方）
- `JNI_OnLoad` と同様に `extern "C"` かつ `JNIEXPORT` で export し、シグネチャ `void JNI_OnUnload(JavaVM* jvm, void* reserved)` を維持する
- 変更対象は `src/android_helper/jni_onload.cc` と `CHANGES.md` のみとする。`run.py build android` が生成する `libSoraUnitySdk.so`（`SoraUnitySdkExamples/Assets/Plugins/SoraUnitySdk/android/arm64-v8a/libSoraUnitySdk.so` にコピーされる）は `SoraUnitySdkExamples/.gitignore` の `/Assets/Plugins/SoraUnitySdk/**/*.so` で無視されるためコミットしない
- 上流 libwebrtc の typo は別途 upstream 修正を検討する（本 issue のスコープ外）

## 完了条件

- `src/android_helper/jni_onload.cc` に `JNI_OnUnLoad` が残っていない（関数名とログメッセージの両方）
- `python3 run.py build android` でビルドした `libSoraUnitySdk.so`（`_build/android/release/sora_unity_sdk/libSoraUnitySdk.so`）を `nm -D` 等で確認し、`JNI_OnUnload` が export されており、`JNI_OnUnLoad` が export されていない
- `CHANGES.md` の `## develop` の本編（`### misc` ではない）に、種別順（CHANGE → ADD → UPDATE → FIX）に従って `[UPDATE]` の後ろへ `[FIX]` を追記し、担当者の `- @ユーザー名` 行を付ける
