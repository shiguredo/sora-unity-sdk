# SoraUnitySdkPostProcessor.cs の到達不能な #else 分岐を削除する

- Priority: Low
- Created: 2026-08-27
- Branch: fmt/remove-post-processor-dead-branch
- Polished: 2026-12-03

## 目的

`SoraUnitySdkExamples/Assets/SoraUnitySdk/Editor/SoraUnitySdkPostProcessor.cs` に残っている `#if UNITY_2019_3_OR_NEWER` / `#else` / `#endif` の分岐を削除する。

## 現状

`SoraUnitySdkPostProcessor.cs` の `OnPostprocessBuild` には `#if UNITY_2019_3_OR_NEWER` / `#else` / `#endif` の分岐が書かれており、`#else` 側は `proj.TargetGuidByName("Unity-iPhone")` の 1 行である。

README と `SoraUnitySdkExamples/README.md` で対応 Unity は 6000.0 / 6000.3 と明記されており、Unity 2019.3 未満はサポート対象外となっている。`UNITY_2019_3_OR_NEWER` はサポート対象の Unity では常に定義されるため、`#else` 分岐は永遠に到達不能な dead ブロックである。

## 設計方針

- `#if UNITY_2019_3_OR_NEWER` / `#else` / `#endif` の分岐ごと削除し、有効な分岐の中身だけを残す
- ファイル全体を囲む `#if UNITY_IOS` は残す。iOS 以外のビルドではこのファイルをコンパイルしない現在の構成を変えない
- `#else` 分岐の削除により、なぜ `GetUnityFrameworkTargetGuid()` を使うのかが見えなくなるため、呼び出しの直前に以下の 1 行コメントを残す

```csharp
        // ビルド設定は Unity-iPhone ターゲットではなく UnityFramework ターゲットへ適用する
        string guid = proj.GetUnityFrameworkTargetGuid();
```

- 挙動変更は無い

## 完了条件

- `SoraUnitySdkPostProcessor.cs` から `#if UNITY_2019_3_OR_NEWER` / `#else` / `#endif` の分岐が消え、`string guid = proj.GetUnityFrameworkTargetGuid();` だけが残っている
- `GetUnityFrameworkTargetGuid()` の呼び出しに、上記の 1 行コメントが付いている
- Unity Editor でビルドターゲットを iOS にしたときにコンパイルエラーが出ない
  - `build.yml` は `run.py build` で C++ のみをビルドし、C# はコンパイルしない。このファイルは `#if UNITY_IOS` 配下にあるため、Unity Editor のビルドターゲットが iOS のときだけコンパイルされる
- サポート対象の Unity (6000.0 / 6000.3) で iOS 向けビルドを行い、生成された `Unity-iPhone.xcodeproj` の UnityFramework ターゲットに `OTHER_LDFLAGS` の `-ObjC`、`ENABLE_BITCODE` の `NO`、VideoToolbox / GLKit / Network の各 framework、`Libraries/libiPhone-lib.a` の設定が入っており、PostProcessor の動作に回帰が無い
