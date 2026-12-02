# SoraSample の日本語ログを英語に統一する

- Priority: High
- Created: 2026-08-27
- Branch: fmt/translate-sample-log-messages
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`SoraUnitySdkExamples/Assets/SoraSample.cs` に日本語のログ出力が残っており、AGENTS.md の「ログメッセージは全て英語にすること」規約に違反している。サンプルはテストではないため英語ログに統一する。併せてサンプル内の英語コメントを日本語化し、コメントと log の言語規約を揃える。

## 現状

`SoraSample.cs` に次のような日本語ログが残っている。

- `Debug.LogError("シグナリング URL が設定されていません")`（`OnClickStart` 内）
- `Debug.LogError("チャンネル ID が設定されていません")`（`OnClickStart` 内）
- `Debug.Log("RPC メッセージの種類が選択されていません")`（`OnClickSendRpc` 内）
- `Debug.LogErrorFormat("RPC timeoutMillis の形式が不正です: ...")`（`RequestRpcWithInspectorSettings` 内）
- `Debug.LogFormat("OnChangeRoute : " + (audioOutputHelper.IsHandsfree() ? "ハンズフリー OFF" : "ハンズフリー ON"))`（`OnChangeRoute` 内）

同時に、サンプル内には次のような英語コメントが残っており、こちらは AGENTS.md の「コメントは全て日本語にすること」規約に違反している。

- `// Start is called before the first frame update`（`Start` メソッドの直前）
- `// Update is called once per frame`（`Update` メソッドの直前）

## 設計方針

- 日本語ログを英語に置き換える（Debug.Log / Debug.LogError / Debug.LogFormat / Debug.LogErrorFormat の全メッセージ）
- 英語の説明コメントを日本語に置き換える
- 変数名や識別子は変更しない
- UI の表示文字列（例: ボタンラベルの「ハンズフリー ON / OFF」）とコメントアウトされたコードは対象外とする
  - コメントアウトされたコード（`AudioTrackSink.OnData` 内の旧デバッグログ、`OnCapturerFrame` 内のサンプルコード）は翻訳しない
  - `OnCapturerFrame` のサンプルコードの整理は `issues/0066-fmt-clean-sora-sample-usings.md` で行う
- 意味を保ちつつ簡潔な英語ログにする（例: `Signaling URL is not set` / `Channel ID is not set` / `RPC message kind is not selected` / `Invalid RPC timeoutMillis format: timeoutMillis={0}` / `OnChangeRoute: handsfree ON/OFF`）
- 不正値を示すログは、翻訳後も元の値を出力し続ける（`RPC timeoutMillis の形式が不正です` の `timeoutMillis={0}` を落とさない）

## 完了条件

- `SoraSample.cs` の Debug.Log 系の実行時ログがすべて英語になっている
- `SoraSample.cs` の説明コメントがすべて日本語になっている
- AGENTS.md の「ログ英語 / コメント日本語」規約に準拠している
