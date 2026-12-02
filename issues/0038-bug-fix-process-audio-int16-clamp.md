# UnityAudioDevice::ProcessAudioData の float から int16 変換で clamp する

- Priority: High
- Created: 2026-08-27
- Branch: feature/fix-process-audio-int16-clamp
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`src/unity_audio_device.h` の `UnityAudioDevice::ProcessAudioData` が入力を `[-1, 1]` 前提でスケールしているため、範囲外の float サンプルや NaN が渡されると `int16_t` への変換が未定義動作になる。入力を明示的に丸めてから `static_cast<int16_t>` で変換し、未定義動作をなくす。

## 現状

`UnityAudioDevice::ProcessAudioData` は Unity から受け取った float サンプルを次のようにスケールしている。

```cpp
      for (int i = 0; i < size; i++) {
#pragma warning(suppress : 4244)
        converted_audio_data_.push_back(data[i] >= 0 ? data[i] * SHRT_MAX
                                                     : data[i] * -SHRT_MIN);
      }
```

問題点:

- 入力値域の契約が無い。`SoraUnitySdkExamples/Assets/SoraUnitySdk/Sora.cs` の `Sora.ProcessAudio` の docstring は 48000Hz Stereo であることだけを要求し、値域を規定していない。`Sora.ProcessAudio` は公開 API なので利用者は任意の float 配列を渡せる。SDK 側は入力が `[-1, 1]` に収まることを前提にできない。
- サンプルの `SoraUnitySdkExamples/Assets/SoraSample.cs` の `Render` コルーチンは `AudioRenderer.Render` の出力を `Sora.ProcessAudio` に渡している。Unity の AudioMixer による増幅や Reverb、Distortion などのエフェクトを経由した音声は `[-1, 1]` を超え得る。この挙動は Unity 側の仕様でありリポジトリ内のソースだけでは検証できないため、範囲外入力があり得る根拠は上記の公開 API の契約が無いことに置く。
- `[INT16_MIN, INT16_MAX]` を超える float から `int16_t` への変換は、C++ 規格の [conv.fpint] により未定義動作になる。未定義動作なので結果は処理系依存だが、x86-64 で clang が生成したコードでは `1.5` は `-16386`、`-1.5` は `16384`、`100.0` は `-100`、`-100.0` は `0` になり、符号反転や無音への巻き戻りが発生する。これはクリッピングではなく、値域を超えた結果の巻き戻りである。
- NaN も未定義動作のまま残る。`std::clamp` は NaN を矯正しない。比較がすべて false になり NaN をそのまま返すため、`static_cast<int16_t>(NaN)` の結果は保証されない。
- `#pragma warning(suppress : 4244)` は MSVC の暗黙変換警告を抑制しているだけで、変換結果の正当性を保証していない。

## 設計方針

- `ProcessAudioData` のサンプル変換部分だけを変更する。`device_buffer_` のアクセスは 0017、`sora_process_audio` と `Sora.ProcessAudio` の引数検証は 0048、`unity_adm_` の寿命は 0015 の範囲であり、本 issue では扱わない。
- 変換を次の手順にする。
  1. `std::isnan` で NaN を検出し、`0.0f` を無音として扱う
  2. `std::clamp` で入力を `[-1.0f, 1.0f]` に丸める
  3. 現行と同じスケール式でスケールする。正値は `SHRT_MAX`、負値は `-SHRT_MIN` を掛ける
  4. `static_cast<int16_t>` で変換する
- スケール後ではなく入力側で clamp する方式を採用する。
  - 入力が `[-1.0f, 1.0f]` に収まるため、現行のスケール式から変換結果が `[SHRT_MIN, SHRT_MAX]` に収まることが直接導ける。`static_cast<int16_t>` の変換が未定義動作にならない
  - 現行のスケール式を変えないため、`[-1, 1]` 内の入力に対する変換結果は現行と同一になる。`1.0f` は `32767`、`-1.0f` は `-32768`、`0.5f` は `16383` になる
  - `±inf` は `std::clamp` により `[-1.0f, 1.0f]` に丸まる
  - スケール後に clamp する方式でも NaN を除いて同じ結果になるが、`std::clamp` の境界を `SHRT_MIN` / `SHRT_MAX` から float に変換する必要があるため、入力側で丸める方式を採る
- NaN の判定は clamp の前に行う。`std::clamp` は NaN を矯正しないため、clamp の後では NaN のままになる。
  - NaN を無音として扱う理由は、値をそのまま変換すると未定義動作になり、NaN を音声として解釈する妥当な値が無いため
- `<algorithm>` (`std::clamp`)、`<climits>` (`SHRT_MIN` / `SHRT_MAX`)、`<cmath>` (`std::isnan`) を明示的にインクルードする。現行は libwebrtc のヘッダー経由の推移的インクルードに依存しており、`std::clamp` は `<algorithm>` で宣言されているため、他のヘッダー経由での利用は規格上保証されない。
- `#pragma warning(suppress : 4244)` を削除する。`static_cast<int16_t>` による明示的な変換では MSVC の C4244 は発生しない。
- `converted_audio_data_` への蓄積と `AudioDeviceBuffer` へ渡すチャンク処理は変更しない。

## 完了条件

- `ProcessAudioData` が `[-1, 1]` 外の float 入力、NaN、`±inf` を安全に扱い、`int16_t` への変換が未定義動作にならない
- 範囲外の値は `SHRT_MIN` / `SHRT_MAX` に丸められて `AudioDeviceBuffer` へ渡る
- NaN は無音 (`0`) として `AudioDeviceBuffer` へ渡る
- `[-1, 1]` 内の入力に対する変換結果が現行と同一である。`1.0f` は `32767`、`-1.0f` は `-32768`、`0.5f` は `16383` になる
- `#pragma warning(suppress : 4244)` が削除され、Windows / macOS / iOS / Android / Ubuntu でビルドが通る
- Unity Mixer で増幅した音声を送信したときに、符号反転や無音への巻き戻りによるノイズが発生しない
- `CHANGES.md` の `## develop` に `[FIX] UnityAudioDevice::ProcessAudioData の float から int16 変換で範囲外の値を clamp する` を、`shiguredo-changelog` の規約どおり担当者の行 (`- @ユーザー名`) 付きで、`### misc` より前 (`[UPDATE]` の後) に追記する
