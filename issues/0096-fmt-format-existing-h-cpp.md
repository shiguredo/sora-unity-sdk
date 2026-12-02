# run.py format で差分が出る既存の .h と .cpp を整形する

- Created: 2026-12-03
- Completed: {YYYY-MM-DD}
- Branch: fmt/format-existing-h-cpp
- Polished: {YYYY-MM-DD}

## 目的

リポジトリの `.clang-format` に従って既存の `.h` と `.cpp` を整形し、`python3 run.py format` を実行しても `.h` と `.cpp` に整形差分が出ない状態にする。

## 現状

`run.py` の `_format` の `patterns` には `src/**/*.h` と `src/**/*.cpp` が含まれている。リポジトリの `.clang-format` 設定で clang-format 18.1.8 と 23.1.5 を使って `--dry-run --Werror` を実行すると、次の 9 ファイルが整形されていないと判定される。

- `src/unity.cpp`、`src/unity.h`
- `src/unity/IUnityGraphics.h`、`src/unity/IUnityGraphicsD3D11.h`、`src/unity/IUnityGraphicsD3D12.h`、`src/unity/IUnityGraphicsMetal.h`、`src/unity/IUnityGraphicsVulkan.h`、`src/unity/IUnityInterface.h`、`src/unity/IUnityRenderingExtensions.h`

これらは `.mm` と `.cc` を整形対象に加える `issues/0072-bug-fix-run-py-format-patterns.md` の対象外であり、本 issue で扱う。

`src/unity/` 配下の 7 ファイルは Unity Native Plugin API のヘッダーで、Unity 側の書式 (Allman ブレース、4 スペースインデント、`#define` のインデント) のまま残っている。`src/unity.cpp` と `src/unity.h` は引数の折り返しと 1 行の長さが `.clang-format` の設定 (Chromium、ColumnLimit 80) と一致していない。

差分はいずれも整形による空白・改行・行継続の変更のみで、コードの意味は変わらない。`.github/workflows/build.yml` は `python3 run.py format` を実行していないため、この状態は CI でも検出されない。

## 設計方針

- `python3 run.py format` を実行して 9 ファイルに整形を適用する
- 整形のみを行い、コードの挙動は変えない
- `.clang-format` と `run.py` は変更しない
- `src/unity/` 配下のヘッダーは Unity が提供するファイルだが、`run.py` の `_format` の対象に含まれているため、リポジトリの `.clang-format` に従って整形する

## 完了条件

- 9 ファイルに対して `clang-format --dry-run --Werror` が成功する
- `python3 run.py format` を実行しても、本 issue が対象とする 9 ファイルに差分が出ない
- 変更が整形によるものだけで、コードの挙動が変わっていない
