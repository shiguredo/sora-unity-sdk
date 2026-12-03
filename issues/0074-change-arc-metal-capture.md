# Metal キャプチャで `-fobjc-arc` を有効化してストロング参照で保持する設計に変更する

- Created: 2026-08-29
- Completed: {YYYY-MM-DD}
- Branch: feature/change-arc-metal-capture
- Polished: 2026-12-03

## 目的

macOS / iOS ターゲットの Objective-C++ コードを ARC (Automatic Reference Counting) でビルドし、Metal キャプチャが保持するテクスチャをストロング参照で管理できるようにする。MRC (Manual Retain Count) 前提の手動 `release` を廃し、解放漏れを構造的に防ぐ。

## 現状

`CMakeLists.txt` の macOS (`macos_x86_64` / `macos_arm64`) ターゲットと iOS (`ios`) ターゲットの `target_compile_options` に `-fobjc-arc` の指定がなく、`.mm` ファイルは MRC でビルドされている。

`src/unity_camera_capturer.h` の `UnityCameraCapturer::MetalImpl` は `frame_texture_` を `void*` 型で保持している。`src/unity_camera_capturer_metal.mm` の `MetalImpl::Init` は、Cocoa の命名規則上 retainCount 1 で返る `newTextureWithDescriptor:` メソッドが生成したテクスチャを `void*` 型の `frame_texture_` に暗黙変換して保存しており、MRC では呼び出し側の明示的な `release` が必要になる。

現時点では `MetalImpl` にデストラクタも明示的な `release` もなく、テクスチャは解放されずにリークしたままである。open の `issues/0010-bug-fix-metal-texture-leak.md` は、デストラクタで明示的な `release` を呼ぶ MRC 前提の対症療法を提案しているが、テクスチャの生成・解放を呼び出し側が手動で管理し続ける限り解放漏れのリスクは常に付きまとう。本 issue はその MRC アプローチを置き換え、ARC 導入で解放漏れを構造的に防ぐ。

## 設計方針

- `CMakeLists.txt` の macOS / iOS ターゲットの `target_compile_options` に `$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>` を追加する。`-fobjc-arc` は `.mm` のコンパイルにのみ意味を持つため、ObjC++ に限定して指定する
- `src/unity_camera_capturer.h` は `unity_camera_capturer.cpp` や `src/sora.cpp` などの C++ 翻訳単位からもインクルードされ、`UnityCameraCapturer::Init` の `kUnityGfxRendererMetal` 分岐で `MetalImpl` を `new` するため、`MetalImpl` のメンバに `id<MTLTexture>` のような Objective-C 型を導入することはできない（`id` は C++ では未定義となりビルドが失敗する）。そこで `MetalImpl` に PIMPL を導入し、ヘッダには不透明なストレージ型の前方宣言と `std::unique_ptr` のメンバだけを置く（例: `struct Storage;` と `std::unique_ptr<Storage> storage_;`）。`frame_texture_` はヘッダから削除し、`id<MTLTexture>` のストロング参照としてストレージ型の定義とともに `unity_camera_capturer_metal.mm` 側に置く。ストレージの生成は `.mm` 側の `MetalImpl::Init` で行う（ヘッダのデフォルトメンバ初期化子で `std::make_unique<Storage>()` を呼ぶと、`Storage` が不完全型のまま C++ 翻訳単位で実体化されてコンパイルエラーになるため）。`MetalImpl` のデフォルトコンストラクタとデストラクタは、`std::unique_ptr<Storage>` の破棄が C++ 翻訳単位で実体化されないよう、ヘッダに `MetalImpl();` と `~MetalImpl() override;` を宣言し、定義は `.mm` 側に置く（デフォルトコンストラクタを宣言しない場合、`unity_camera_capturer.cpp` の `new MetalImpl()` で暗黙のデフォルトコンストラクタが実体化され、不完全型の `Storage` に対する `std::unique_ptr` のデストラクタが要求されてコンパイルエラーになる）
- `src/unity_camera_capturer_metal.mm` の `MetalImpl::Init` は `newTextureWithDescriptor:` が返すテクスチャをストレージのストロング参照へ代入する。ARC 有効化後は `void*` と `id` の相互変換に明示的なキャストが必要になる（所有権を持たずに参照する場合は `__bridge`、所有権を `void*` に移す場合は `__bridge_retained`、`void*` から所有権を受け取る場合は `__bridge_transfer`）。ストレージの `frame_texture_` は `id<MTLTexture>` のストロング参照なので、`newTextureWithDescriptor:` の戻り値はそのまま代入でき、`__bridge_retained` を使うとコンパイルエラーになる点に注意する。`MetalImpl::Capture` も同じストレージの `frame_texture_` を参照するように変更する
- `camera_texture_` は Unity 側が所有するテクスチャのため、MetalImpl は所有権を持たずに参照する（強参照で保持すると Unity 側と所有権が重複する）。ヘッダでは `void*` のまま維持し、`unity_camera_capturer_metal.mm` 内で使用する際は `__bridge` キャストで非所有参照を得る。`__unsafe_unretained` で保持する場合も `.mm` 側の型で行い、ヘッダには Objective-C 型を置かない
- `src/mac_helper/ios_audio_init.mm` の `IosAudioInit` が ARC 下で正しくビルド・動作することを確認する
- MRC 前提で書かれた明示的な `release` 呼び出しが残っている場合は削除する。`issues/0010-bug-fix-metal-texture-leak.md` の MRC 修正が本対応より先に実装された場合も、ARC 下では `release` の直接呼び出しがコンパイルエラーになるため、そのデストラクタと `release` を削除してストロング参照に置き換える

## 完了条件

- macOS / iOS ターゲットのビルドが成功し、`-fobjc-arc` が有効になって、Metal キャプチャが生成したテクスチャがストロング参照で保持され、明示的な `release` が不要になる
- Instruments 等で `Connect` / `SwitchCamera` を繰り返し実行しても、テクスチャのリークや二重解放が発生しないことを確認する
