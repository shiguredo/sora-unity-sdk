# P/Invoke と delegate の文字列マーシャリングに UTF-8 を明示指定して Windows での文字化けを防ぐ

- Priority: Critical
- Created: 2026-08-27
- Branch: feature/fix-pinvoke-charset-utf8
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`SoraUnitySdkExamples/Assets/SoraUnitySdk/Sora.cs` の `[DllImport]` と delegate 定義は、文字列のマーシャリング方法を明示していない。`DllImport` の `CharSet` の既定値は `CharSet.Ansi` であり、.NET の仕様では Windows でシステム ANSI コードページ (日本語 Windows なら CP932) を使って `string` と `char*` を変換する。一方、ネイティブ側 (`src/unity.cpp` / `src/sora.cpp`) は `std::string` の UTF-8 バイト列をやり取りする前提で、`jsonif` も UTF-8 の JSON を前提とする。

現行の Unity の Mono / IL2CPP は `CharSet.Ansi` を UTF-8 として扱うため (現状を参照)、現状の Windows ビルドでも文字列は UTF-8 で渡る。しかし、その挙動はランタイムの実装依存であり、`Sora.cs` の宣言からは UTF-8 であることが読み取れない。ランタイムが .NET の仕様どおり ANSI コードページで変換する実装に変わると、日本語や絵文字を含む channelId / metadata / label が Windows で壊れる。UTF-8 マーシャリングを明示指定して、この暗黙依存を排除する。

また、Windows での日本語文字列の疎通確認はリリース検証 (`issues/0006-release-verify-2026.2.0.md`) に項目が無い。

## 現状

### `Sora.cs` の宣言

`Sora.cs` には `[DllImport(DllName)]` が 69 件あり、すべて `CharSet` を指定していない。このうち `string` 引数を持つものは 15 件:

- `sora_connect` / `sora_switch_camera` / `sora_send_message` / `sora_setenv`
- `sora_get_video_codec_capability_size` / `sora_get_video_codec_capability`
- `sora_video_codec_preference_has_implementation` / `sora_video_codec_preference_merge_size` / `sora_video_codec_preference_merge`
- `sora_create_video_codec_preference_from_implementation_size` / `sora_create_video_codec_preference_from_implementation`
- `sora_video_codec_capability_to_json_size` / `sora_video_codec_capability_to_json`
- `sora_video_codec_preference_to_json_size` / `sora_video_codec_preference_to_json`

`Sora.cs` には `[UnmanagedFunctionPointer]` 属性が 1 つも無く、delegate は属性なしで宣言されている。呼び出し規約は既定の `Winapi`、文字列は既定の `CharSet.Ansi` になる。`string` 引数を持つ delegate は 14 件:

- `AddTrackCallbackDelegate` / `RemoveTrackCallbackDelegate` / `MediaStreamTrackCallbackDelegate` / `RemoveMediaStreamTrackCallbackDelegate`
- `SetOfferCallbackDelegate` / `NotifyCallbackDelegate` / `PushCallbackDelegate` / `MessageCallbackDelegate` / `RpcCallbackDelegate`
- `DisconnectCallbackDelegate` / `DataChannelCallbackDelegate` / `CapturerFrameCallbackDelegate` / `StatsCallbackDelegate` / `DeviceEnumCallbackDelegate`

代表例:

```csharp
[DllImport(DllName)]
private static extern void sora_send_message(IntPtr p, string label, [In] byte[] buf, int size);
```

```csharp
private delegate void RpcCallbackDelegate(string json, IntPtr userdata);
```

### ネイティブ側

`src/unity.cpp` の `sora_connect` は `jsonif::from_json` で UTF-8 の JSON をパースし、`sora_send_message` は `label` を `std::string` として扱う。`src/unity.cpp` の各コールバックは `data.c_str()` をそのまま `const char*` として渡す。`src/sora.cpp` の `std::function<void(std::string)>` も UTF-8 のバイト列を前提とする。

### 現行の Unity ランタイムの挙動

- Mono は全プラットフォームで文字列マーシャリングに UTF-8 を使う (Mono 公式ドキュメント "Interop with Native Libraries" (`https://www.mono-project.com/docs/advanced/pinvoke/`) の "Mono on all platforms currently uses UTF-8 encoding for all string marshaling operations")。Unity の Mono も `MONO_MARSHAL_CONV_STR_LPSTR` を UTF-8 変換に割り当てており、Windows 実装も `g_utf16_to_utf8` を使う (Unity-Technologies/mono の `mono/metadata/marshal-ilgen.c` と `mono/metadata/marshal-windows.c`)
- IL2CPP も `PlatformInvoke::MarshalCSharpStringToCppString` で UTF-16 から UTF-8 へ変換し、`PlatformInvoke::MarshalCppStringToCSharpStringResult` で UTF-8 から `Il2CppString` を作る (libil2cpp の `vm/PlatformInvoke.cpp`。Unity のインストール先では `Editor/Data/il2cpp/libil2cpp/vm/PlatformInvoke.cpp`)
- サンプルの `SoraUnitySdkExamples/ProjectSettings/ProjectSettings.asset` は `scriptingBackend` で Android のみ IL2CPP を指定している。Windows / macOS / Ubuntu のスタンドアロンは既定の Mono、Android / iOS は IL2CPP になる (Unity 6.3 の「Scripting back ends」の "On platforms that support both back ends, Mono is the default")

したがって、現行の Unity ランタイムでは `CharSet.Ansi` のままでも UTF-8 で通る。問題は、その挙動が `Sora.cs` の宣言に現れておらず、ランタイムの実装に依存していることにある。

### 検証状況

`issues/0006-release-verify-2026.2.0.md` の Windows (`windows_x86_64`) の検証は sendrecv の疎通のみで、日本語文字列を含む値での確認は記録されていない。sendrecv + simulcast も Windows では未確認。

### 他の issue との関係

`issues/0031-bug-fix-video-codec-capability-race.md` が `sora_get_video_codec_capability_size` / `sora_get_video_codec_capability` の 2 段階 API を 1 コールの API に置き換える。0031 が先にマージされた場合は、置き換え後の宣言に同じ UTF-8 マーシャリングを適用する。

## 設計方針

- 全 `[DllImport(DllName)]` (現時点で 69 件) に `CharSet = CharSet.Ansi` を明示する。`CharSet.Ansi` を明示するだけでは変換方法は変わらないため、UTF-8 マーシャリングは各 `string` 引数で指定する
- `string` 引数を持つすべての `[DllImport]` (現時点で 15 件) の各 `string` 引数に `[MarshalAs(UnmanagedType.LPUTF8Str)]` を付与する。これが UTF-8 マーシャリングを実現する指定であり、Unity 公式ドキュメント「Pass strings between C# and native code」(旧 slug: `plug-ins-native-pass-strings`) が推奨する方法
- 全 delegate 定義 (現時点で 18 件) に `[UnmanagedFunctionPointer(CallingConvention.Cdecl, CharSet = CharSet.Ansi)]` を付与する。現状は属性が無く呼び出し規約が既定の `Winapi` になっているため、ネイティブ側の cdecl の関数ポインタに合わせて `Cdecl` を明示する。`string` 引数を持つ 14 件の各 `string` 引数には `[MarshalAs(UnmanagedType.LPUTF8Str)]` を付与する
- `[LibraryImport]` (.NET 7 の source-generated P/Invoke) は、Unity の Roslyn (C# 9.0) と BCL に `LibraryImportAttribute` が無いため利用できない。対象外とする
- (a) が何らかのバックエンドで機能しないと判明した場合のみ、`string` を `byte[]` (UTF-8 バイト列) に変更し、C# 側で `Encoding.UTF8` を使って手動マーシャリングする (b) を採用する。Android / iOS は IL2CPP なので、(a) が IL2CPP でも機能することを実機確認で検証する
- `Sora.cs` 内で string を扱う境界を全件洗い出す。`[DllImport]` は `string` を含む `extern` を、delegate は `string` を含む宣言を grep で列挙し、すべてに `[MarshalAs(UnmanagedType.LPUTF8Str)]` が付いていることを確認する

## 完了条件

- `Sora.cs` の `string` 引数を持つすべての `[DllImport]` (現時点で 15 件) と、`string` 引数を持つすべての delegate (現時点で 14 件) に `[MarshalAs(UnmanagedType.LPUTF8Str)]` が付いている
- 全 `[DllImport]` (現時点で 69 件) に `CharSet = CharSet.Ansi` が付いている
- 全 delegate 定義 (現時点で 18 件) に `[UnmanagedFunctionPointer(CallingConvention.Cdecl, CharSet = CharSet.Ansi)]` が付いている
- Windows 日本語環境で、日本語や絵文字を含む channelId / metadata / label を送受信して文字化けしないこと。受信する connection_id などの文字列も文字化けしないこと
- macOS / Ubuntu / Android / iOS で既存の挙動に regression が発生していないこと。Android / iOS は IL2CPP での (a) の動作確認を兼ねる
- `issues/0006-release-verify-2026.2.0.md` の「sendrecv で送受信する」の Windows の確認内容に、日本語文字列を含む channelId / metadata / label での疎通確認を追加する
- `CHANGES.md` の `## develop` に `[FIX] P/Invoke と delegate の文字列マーシャリングに UTF-8 を明示指定する` を追記する
