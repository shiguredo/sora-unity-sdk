# Sora::SetADMVolume の volume を範囲に clamp する

- Priority: Medium
- Created: 2026-08-27
- Branch: feature/fix-set-adm-volume-clamp
- Polished: 2026-12-02

## 目的

`src/sora.cpp` の `Sora::SetADMVolume` は入力 volume が `[0.0, 1.0]` の範囲であることを前提にしているが、範囲外値のガードが無い。負値は計算結果が負になった場合に `uint32_t` への変換が未定義動作になり、処理系によっては巨大値に化けて意図せずスピーカーやマイクの音量が最大化される。`1.0` 超の値は計算結果が `max_volume` を超え、値が十分大きい場合は `uint32_t` の範囲も超えて未定義動作になる。NaN は浮動小数から整数への変換結果自体が保証されない。C++ 側で volume を `[0.0, 1.0]` に clamp し、NaN は不正な入力として拒否する。

## 現状

`Sora::SetADMVolume` は次の計算を行っている。

- `min_volume + (volume * (max_volume - min_volume))` を `static_cast<uint32_t>` で `uint32_t` にキャスト

問題点:

- `volume < 0` の場合、計算結果が負になることがあり、その場合 `static_cast<uint32_t>` は未定義動作になる（[conv.fpint]）。処理系によっては巨大値に化けて音量が最大化される。
- `volume > 1.0` の場合、計算結果が `max_volume` を超える。`volume` が十分大きいと `uint32_t` の範囲も超えて未定義動作になる。
- NaN は `std::clamp` でも矯正されず（比較がすべて false になり NaN のまま返る）、`uint32_t` への静的キャストの変換結果が保証されない。
- C# 側の docstring は `[0.0, 1.0]` を要求しているが、C++ 側で契約が守られていることをチェックしていない。
- `Sora::InitADM` も `SetADMVolume` を呼ぶため、`Sora.Config.AudioSpeakerVolume` / `AudioMicrophoneVolume` に不正な値を設定した場合も同じ問題が起きる。
- 利用者のミスや Config への不正な値の設定で、意図せず音量最大化される事故が起きうる。

## 設計方針

- 関数先頭で `std::isnan(volume)` を判定し、NaN の場合は既存の失敗経路と同様に英語の警告ログを出して `false` を返す（不正な入力として拒否する）。`std::clamp` は NaN を矯正しないため、NaN の判定は clamp より前に行う。
- その後 `volume = std::clamp(volume, 0.0, 1.0)` で `[0.0, 1.0]` に丸める。
- 負値・`1.0` 超・NaN の扱いをコメントで明記する。
- `<algorithm>` (`std::clamp`) と `<cmath>` (`std::isnan`) を `src/sora.cpp` で明示的にインクルードする。現行はこれらのヘッダーを直接インクルードしていないため、推移的インクルードに依存せず明示的に追加する。
- `Sora::InitADM` の戻り値の扱いは変更しない。現行どおり `SetADMVolume` の戻り値は無視し、音量設定は best-effort とする。
- C# 側の docstring は `Sora.cs` の `SetSpeakerVolume` / `SetMicrophoneVolume` が `[0.0, 1.0]` を要求しており、clamp の期待範囲と一致している。NaN を渡した場合は `false` を返すが、docstring の「設定に成功した場合は true を返します」と矛盾しないため、C# 側の変更は不要（確認済み）。

## 完了条件

- `SetADMVolume` に `std::isnan` と `std::clamp` によるガードが入っている
- 負値は `0.0` に、`1.0` 超は `1.0` に丸められ、`uint32_t` への変換が未定義動作にならない
- NaN は `false` を返し、音量が変更されない
- `Sora::InitADM` 経由の `Sora.Config.AudioSpeakerVolume` / `AudioMicrophoneVolume` と、`Sora.SetSpeakerVolume` / `Sora.SetMicrophoneVolume` のいずれでも同じガードが効く
- `CHANGES.md` の `## develop` に `- [FIX] Sora::SetADMVolume の volume を [0.0, 1.0] の範囲に clamp する` を担当者の行 (`- @ユーザー名`) 付きで、`### misc` より前 (`[UPDATE]` の後) に追記する
