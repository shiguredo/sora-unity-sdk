# README と CHANGES.md に NVIDIA Pascal 世代以前の GPU サポート廃止を記載する

- Created: 2026-12-02
- Completed: {YYYY-MM-DD}
- Branch: feature/update-readme-nvidia-pascal-deprecation
- Polished: 2026-12-03
- Milestone: 2026.2.0

## 目的

sora-cpp-sdk 2026.2.0 で NVIDIA Pascal 世代以前の GPU サポートが廃止された。sora-unity-sdk は `DEPS` の `SORA_CPP_SDK_VERSION` で 2026.2.1 を参照しており、`VideoCodecImplementation.NvidiaVideoCodec` を利用する GTX 10 シリーズでは NVIDIA のハードウェアエンコーダー / デコーダーが使えなくなる。この挙動を利用者へ周知する。

## 現状

- sora-cpp-sdk 2026.2.0 の変更履歴に `[CHANGE] NVIDIA Pascal 世代以前の GPU サポートを廃止する` があり、CUDA 13 で Maxwell / Pascal / Volta (sm_50 〜 sm_70) のサポートが廃止されたため、CUDA カーネルのターゲットを `sm_60` から `sm_75` (Turing) 以降に変更した。その結果、GTX 10 シリーズ (GTX 1060 / 1080 など) では NVIDIA ハードウェアエンコーダー / デコーダーが利用できなくなる
- `README.md` の「対応機能」には NVIDIA VIDEO CODEC の H.264 / H.265 / VP8 / VP9 対応が列挙されているが、GTX 10 シリーズが対象外である旨の記載がない
- `CHANGES.md` の `## develop` の `[UPDATE]` エントリ「Sora C++ SDK を `2026.2.1` に上げる」にも、Pascal 世代以前のサポート廃止の記載がない
- `issues/closed/0004-update-sora-cpp-sdk-2026.2.1.md` の設計方針では、依存追従に伴う利用者への影響を `CHANGES.md` の [UPDATE] エントリ内で周知するとしていたが、0004 完了時点では反映されていない

## 設計方針

- `README.md` の「対応機能」の NVIDIA VIDEO CODEC の項目に、GTX 10 シリーズ (Pascal 世代以前) では NVIDIA のハードウェアエンコーダー / デコーダーが利用できず、NVIDIA の実装が利用できない場合は `Sora.VideoCodecPreference.GetHardwareAcceleratorPreference` の優先度に従って利用可能な他の実装（Intel VPL や `Internal` のソフトウェア実装など）が使われる旨を追記する
- `CHANGES.md` の `## develop` の `[UPDATE]` エントリ「Sora C++ SDK を `2026.2.1` に上げる」のサブ項目に、NVIDIA Pascal 世代以前の GPU サポートが廃止された旨を追記する
- Pascal 世代以前のサポート廃止に関する記載内容は sora-cpp-sdk 2026.2.0 の変更履歴の文言に合わせる

## 完了条件

- `README.md` の「対応機能」の NVIDIA VIDEO CODEC の項目に、GTX 10 シリーズ (Pascal 世代以前) では NVIDIA のハードウェアエンコーダー / デコーダーが利用できない旨と、NVIDIA の実装が利用できない場合は `Sora.VideoCodecPreference.GetHardwareAcceleratorPreference` の優先度に従って利用可能な他の実装が使われる旨が記載されている
- `CHANGES.md` の `## develop` の `[UPDATE]` エントリ「Sora C++ SDK を `2026.2.1` に上げる」のサブ項目に、NVIDIA Pascal 世代以前の GPU サポートが廃止された旨が記載されている

## 解決方法

未着手
