# Vulkan graphicsQueue の外部同期違反を解消する

- Priority: High
- Created: 2026-08-27
- Branch: feature/fix-vulkan-queue-external-sync
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`UnityCameraCapturer::VulkanImpl` が Unity 共有の `graphicsQueue` に対してロックなしで `vkQueueSubmit` / `vkQueueWaitIdle` を呼び出しており、Vulkan 1.3 Spec §3.6 "Threading Behavior" の外部同期契約 (VkQueue is Externally Synchronized) に違反している。また `vkQueueWaitIdle` は queue 全体の idle を待つため、Unity が同時に submit した描画コマンドの完了までホスト側をブロックし、待機時間が不定になってフレームレートが不安定になる。

## 現状

`src/unity_camera_capturer_vulkan.cpp` の `VulkanImpl::Capture` は次のように動作する:

```cpp
IUnityGraphicsVulkan* graphics =
    context_->GetInterfaces()->Get<IUnityGraphicsVulkan>();
UnityVulkanInstance instance = graphics->Instance();
VkDevice device = instance.device;
VkQueue queue = instance.graphicsQueue;
...
vkQueueSubmit(queue, 1, &submitInfo, VK_NULL_HANDLE);
vkQueueWaitIdle(queue);
```

`Capture` は `src/sora.cpp` の `Sora::RenderCallbackStatic` → `Sora::RenderCallback` → `UnityCameraCapturer::OnRender` → `VulkanImpl::Capture` の経路で、Unity のレンダースレッド上のプラグインイベントコールバックから呼ばれる。このイベントは `SoraUnitySdkExamples/Assets/SoraUnitySdk/Sora.cs` の `OnRender` が `GL.IssuePluginEvent` で発行しており、`ConfigureEvent` / `AccessQueue` を呼んでいないためデフォルト (`kUnityVulkanGraphicsQueueAccess_DontCare`) のままである。

`IUnityGraphicsVulkan::Instance().graphicsQueue` は Unity 自身も描画コマンドを流している共有の `VkQueue`。Vulkan 1.3 Spec §3.6 "Threading Behavior" の Externally Synchronized Parameters 表で `VkQueue` は外部同期対象と定義されており、同一 queue に対する `vkQueueSubmit` / `vkQueueSubmit2` / `vkQueueWaitIdle` / `vkQueuePresentKHR` は複数スレッドから同時に呼び出せない。Unity 内部の submission と衝突する可能性がある。

さらに `vkQueueWaitIdle(queue)` は、その graphicsQueue 上で Unity が submit した未完了の描画コマンドも含めて queue 全体の処理完了までホスト側をブロックする。Unity が同時に submit した work も待機対象になり得るため、待機時間が不定になり、フレームレートが不安定になる。

`src/unity/IUnityGraphicsVulkan.h` には次の制約が明記されている。

- plugin event callback から `graphicsQueue` への submission は、`ConfigureEvent` で `kUnityVulkanGraphicsQueueAccess_Allow` に設定したイベントか `AccessQueue` 経由のみが許可される。デフォルト状態 (`kUnityVulkanGraphicsQueueAccess_DontCare`) のイベントコールバックからは "no work must be submitted to UnityVulkanInstance::graphicsQueue from the plugin event callback" と submit が禁止されている
- `AccessTexture` は "Must not be called from event callbacks configured for queue access (UnityVulkanGraphicsQueueAccess_Allow) or from a AccessQueue callback of an event" であり、queue access が有効な文脈からは呼べない
- `AccessQueue` は "This is an alternative to using ConfigureEvent with kUnityVulkanGraphicsQueueAccess_Allow" であり、指定したコールバックに graphicsQueue への submit を許可する。`flush` が true の場合は "all Unity command buffers of this frame are submitted before UnityQueueAccessCallback" となる
- `AccessQueue` のコールバックは "may or may not be called synchronously or from the submission thread" であり、同期呼び出しとは限らない
- `CommandRecordingState` は Unity の現在の command buffer を取得して recording させる API であり、自前の submit を不要にできるが、Unity 側の submit に自前の `VkFence` を付けられないため、コピー完了を待って読み取る本実装では使わない

現在の実装はこれらの API を使わず、デフォルト状態のイベントコールバックから直接 `vkQueueSubmit` / `vkQueueWaitIdle` しており、Unity の定める契約に反している。

## 設計方針

- 描画イベントはデフォルト (queue access なし) のままにし、`VulkanImpl::Capture` の中で `AccessTexture` により Unity カメラテクスチャの `VkImage` を取得してバリアを挿入する (現行どおり)
  - queue access なしのイベントコールバックなので `AccessTexture` を呼べる
- graphicsQueue への submit は `AccessQueue` で取得した queue access 付きコールバック内でのみ行う
  - `ConfigureEvent` で `kUnityVulkanGraphicsQueueAccess_Allow` に設定する方式は採らない。そのイベントコールバック内では `AccessTexture` を呼べないため、`AccessTexture` 用と submit 用の 2 つのイベントが必要になり、`Sora.cs` の `OnRender` とネイティブ側のエクスポート関数の追加を伴う
  - `AccessQueue` は 1 つの描画イベント内で `AccessTexture` の後に submit 用コールバックへ遷移でき、C# 側の変更が不要
  - `flush` に true を渡すことで Unity がこのフレームの command buffer を submit してからコールバックが呼ばれる。これにより `AccessTexture` が記録したバリアは自前の submit より先に実行される
  - `AccessQueue` のコールバックは同期呼び出しとは限らないため、`Capture` はコールバックの完了を `std::promise` / `std::future` などの同期手段で待ってから submit の発行結果を確認して戻る
  - submit 用コールバックは `UnityRenderingEventAndData` (`void (UNITY_INTERFACE_API *)(int, void*)`) に一致させる。`eventId` と `userData` はコールバックにそのまま渡されるため、`userData` には `VulkanImpl*` を渡し、command buffer / fence / 完了通知はメンバ経由で扱う。`eventId` はコールバック内で使わない任意の値とする
- `VulkanImpl::Init` で `VkFence` を作成し、`~VulkanImpl` で破棄する
  - `Capture` で submit 済みかどうかをフラグで管理する。未 submit の場合は `vkWaitForFences` を呼ばない (作成直後の fence は unsignaled のため、待つと停止する)
  - `~VulkanImpl` では、未完了の submission がある場合は fence を待ってから command pool / memory / image を破棄する
- command buffer は `VulkanImpl::Init` で 1 本確保して再利用する
  - `VkCommandPoolCreateInfo::flags` に `VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT` を追加する
  - 前フレームの fence を待ってから `vkResetCommandBuffer` して記録し直し、fence が signal するまでリセット・解放しない
- `VulkanImpl::Capture` の流れを次のように変更する
  1. 前フレームで submit した submission がある場合は `vkWaitForFences(fence_, UINT64_MAX)` で完了を待つ
  2. 前フレームのコピー結果 (`image_`) を `vkMapMemory` / `memcpy` / `libyuv::ARGBToI420` で読み取り、I420 バッファを作る (初回呼び出し時は読み取る結果が無いため I420 バッファは作らない)
  3. `AccessTexture` で今フレームの `image.image` を取得する (現行どおり)
  4. 自前の command buffer を記録する (`vkCmdCopyImage`。`image_` の layout バリアは `issues/0022-bug-fix-vulkan-image-layout-barrier.md` の範囲)
  5. `AccessQueue(SubmitCallback, 0, this, true)` を呼ぶ
  6. `SubmitCallback` で `vkResetFences` と `vkQueueSubmit(..., fence_)` を実行し、submit の発行結果を通知する
  7. 通知を受けたら、手順 2 で作った I420 バッファ (初回は `nullptr`) を返す
- 読み取りを 1 フレーム遅延させる理由
  - `flush` が true の `AccessQueue` では Unity がこのフレームの command buffer を submit してからコールバックが呼ばれる。今フレームのコピーは Unity の描画より後に実行されるため、同じフレーム内で fence を待つとレンダースレッドがフレーム全体の GPU 処理を待つことになる
  - 1 フレーム前の submission を待つ方式なら、待機対象は前フレームのコピーであり、通常は既に完了しているためレンダースレッドを止めない
  - 読み取る `image_` は前フレームのコピー結果であり、今フレームのコピーで上書きされる前に読み取る
- `vkQueueWaitIdle` を削除する
  - `vkWaitForFences` は自分の submission の完了だけを待つため、queue 全体の idle を要求しない
  - 自分の submission より後に Unity が submit した work は待たない
  - ただし同じ queue は投入順に実行されるため、自分の submission より前に submit された Unity の work の完了は待つ
  - 現行の `vkQueueWaitIdle` は呼び出し時点で Unity が同時に submit した work も待機対象になり得るため、待機時間が不定になる。fence 待機はこの不定性をなくす
- 待機は `vkQueueWaitIdle` と同じく無限待機 (`UINT64_MAX`) とし、タイムアウト処理は本 issue の対象外とする
  - `AccessQueue` のコールバック完了待ちも同様に無限待機とし、コールバックが呼ばれない場合の打ち切りは本 issue の対象外とする
- `graphicsQueue` とは別の `VkQueue` を使う案は採らない
  - `VkQueue` は `VkDevice` 作成時の `queueCreateInfo` で作られ、`vkGetDeviceQueue` は同じ `queueFamilyIndex` / `queueIndex` に対して同じ `VkQueue` を返す
  - Unity が `VkDevice` を作る際の `queueCreateInfo` はプラグインが指定できないため、`graphicsQueue` 以外の queue の存在を当てにできない
- `issues/0022-bug-fix-vulkan-image-layout-barrier.md` と `issues/0019-bug-fix-vulkan-host-coherent.md` は同じ `VulkanImpl::Init` / `VulkanImpl::Capture` を変更対象とするため、実装順序と相互影響を調整する
  - 本 issue は submit 経路と queue access の取得方法のみを変更し、`image_` の layout バリアとメモリタイプ要求には触れない
  - 本 issue の完了条件のうち validation layer と実機での映像確認は、0022 と 0019 の実装後に判定する

## 完了条件

- `VulkanImpl::Capture` が `vkQueueWaitIdle` を呼んでいない
- `vkQueueSubmit` が `AccessQueue` で取得した queue access 付きコールバックからのみ呼ばれている
- `AccessTexture` が queue access 付きコールバックから呼ばれていない
- Vulkan validation layer の thread safety 検証を有効化したビルドで、queue の外部同期違反警告が出ない (`issues/0022-bug-fix-vulkan-image-layout-barrier.md` の実装後に行う)
- Android Vulkan 実機で、修正前後で同一端末・同一シーンのフレームレートを計測し、修正前より悪化していないこと
- Vulkan キャプチャの動作が変わっていない (正しい映像がキャプチャされる。読み取りが 1 フレーム遅延する点は許容する。`issues/0019-bug-fix-vulkan-host-coherent.md` と `issues/0022-bug-fix-vulkan-image-layout-barrier.md` の実装後に確認する)
- `CHANGES.md` の `## develop` に `[FIX] Vulkan graphicsQueue の外部同期違反を解消する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで追記する
