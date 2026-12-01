# Vulkan キャプチャに HOST_COHERENT を要求または vkInvalidateMappedMemoryRanges を追加する

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-vulkan-host-coherent
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`UnityCameraCapturer::VulkanImpl` がメモリタイプ要求に `HOST_COHERENT` を含めておらず、`vkInvalidateMappedMemoryRanges` も呼んでいないため、Adreno / Mali などノンコヒーレントな HOST_VISIBLE メモリを引く端末では GPU の書き込みが CPU 側のキャッシュに反映されず、`vkMapMemory` 後の `std::memcpy` が古い / 未定義のバイト列を読む。Android Vulkan 環境で映像が化ける実バグ。Vulkan 1.3 Spec §11.2.15 "Host Access to Device Memory Objects" の要求に反する。

## 現状

`src/unity_camera_capturer_vulkan.cpp` の `VulkanImpl::Init` は次のようにメモリタイプを要求する:

```cpp
int prop = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
for (uint32_t i = 0; i < mem_properties.memoryTypeCount; ++i) {
  int flags = mem_properties.memoryTypes[i].propertyFlags;
  RTC_LOG(LS_INFO) << "type[" << i << "]=" << flags;
  if ((mem_requirements.memoryTypeBits & (1 << i)) &&
      (flags & prop) == prop) {
    allocInfo.memoryTypeIndex = i;
    found = true;
    break;
  }
}
```

要求しているのは `VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT` のみで、`VK_MEMORY_PROPERTY_HOST_COHERENT_BIT` を要求していない。

`VulkanImpl::Capture` は最後に `vkMapMemory` → `std::memcpy` でデータを読み取るが、その前に `vkInvalidateMappedMemoryRanges` を呼ぶ処理は存在しない。

Vulkan 1.3 Spec §11.2.15 "Host Access to Device Memory Objects" によると、ノンコヒーレントなメモリを map しただけでは内容は無効化されず、GPU 書き込み後に `vkInvalidateMappedMemoryRanges` を呼ばない限り、host が map したポインタから読み取った内容は古い / 未定義のバイト列になる。

Qualcomm Adreno や ARM Mali などのモバイル GPU では HOST_VISIBLE かつ非 HOST_COHERENT のメモリタイプが最初にマッチする場合があり、その場合は映像が化ける。

## 設計方針

- メモリタイプ要求に `VK_MEMORY_PROPERTY_HOST_COHERENT_BIT` を追加する

```cpp
int prop = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
```

- `vkInvalidateMappedMemoryRanges` は追加しない。HOST_COHERENT なメモリでは不要であり (Vulkan 1.3 Spec §11.2.15 の Note)、不要な呼び出しは性能上のコストになる
- HOST_COHERENT を持つメモリタイプが見つからなかった場合のフォールバックは設けない
  - 現行の `image_` は `VK_IMAGE_TILING_LINEAR` かつ `VK_IMAGE_CREATE_PROTECTED_BIT` 無しで作成しているため、Vulkan 1.3 Spec §12.8 "Resource Memory Association" により `memoryTypeBits` には HOST_VISIBLE | HOST_COHERENT のメモリタイプが必ず含まれる ("mappable coherent memory can always be attached to these objects")
  - 見つからなかった場合は既存どおり `RTC_LOG(LS_ERROR)` を出力して `false` を返す。ログメッセージは要求する property に合わせて更新する
- queue 外部同期 (`issues/0021-bug-fix-vulkan-queue-external-sync.md`) と `image_` の layout バリア (`issues/0022-bug-fix-vulkan-image-layout-barrier.md`) は同じ `VulkanImpl::Init` / `VulkanImpl::Capture` を変更対象とするため、実装順序と相互影響を調整する
  - host 読み取り前の device → host の memory domain operation (`VK_ACCESS_HOST_READ_BIT` を含むバリア) は `image_` の layout バリア側で扱う。このため Adreno / Mali 実機での確認は `issues/0022-bug-fix-vulkan-image-layout-barrier.md` の実装後に行う
- Android の Adreno / Mali 端末で validation layer を有効化した Debug ビルドを走らせ、警告が出ないことを確認する

## 完了条件

- `VulkanImpl::Init` のメモリタイプ要求が `VK_MEMORY_PROPERTY_HOST_COHERENT_BIT` を含み、`image_` の `memoryTypeBits` から HOST_VISIBLE | HOST_COHERENT のメモリタイプが選択される
- `vkInvalidateMappedMemoryRanges` を追加していない (HOST_COHERENT メモリでは不要)
- Vulkan validation layer 有効化ビルドで、この修正によって新たな警告や VUID 違反が発生しないこと (本バグは validation layer では検出できないため、修正の成否は次の実機確認で判定する)
- Adreno / Mali 系の Android 実機で映像が化けないことを確認する (host 読み取り前の memory domain operation を含む Vulkan 実装全体の確認は `issues/0022-bug-fix-vulkan-image-layout-barrier.md` の実装後に行う)
- `CHANGES.md` の `## develop` に `[FIX] Vulkan キャプチャのメモリタイプ要求に HOST_COHERENT を追加する` を追記する
