# README の libwebrtc バッジ・Copyright・対応 Sora バージョンを更新する

- Priority: High
- Created: 2026-08-27
- Branch: feature/update-readme-badges-and-versions
- Polished: 2026-12-02
- Milestone: 2026.2.0

## 目的

`README.md` の libwebrtc バッジ、Copyright、対応 Sora バージョンが古い記載のままになっている。develop の実態および `DEPS` と一致させる。

## 現状

`README.md` に次の古い記載が残っている。

- libwebrtc バッジ: ラベルが `144.7559`、リンク先が `branch-heads/7559` を指しているが、`DEPS` は `WEBRTC_BUILD_VERSION=m150.7871.3.1`
- Copyright: `README.md` の「ライセンス」セクションにある `Copyright 2019-2025, Wandbox LLC (Original Author)` と `Copyright 2019-2025, Shiguredo Inc.` の 2 行がそのまま。2026 年のリリースに向けて 2026 に更新すべき
- 対応 Sora バージョン: `README.md` の「システム条件」に `WebRTC SFU Sora 2025.1.0 以降` と記載されているが、CHANGES.md 2026.1.0 で追加した `RPC 機能` と `simulcast_request_rid` は Sora 2025.2 以降でのみ利用可能。実質必要な Sora バージョンは 2025.2.0 以降

なお、`SoraUnitySdkExamples/README.md` の「対応 Sora バージョン」にも `WebRTC SFU Sora 2025.1.0 以降` と同じ記載がある。

## 設計方針

- `README.md` の libwebrtc バッジの URL を `branch-heads/7871` に更新し、ラベルを `144.7559` から `150.7871` に更新する
  - ラベルはこれまでの慣例どおり `m` プレフィックスを付けない（`DEPS` の `m150.7871.3.1` 表記とは異なる）
- `README.md` の「ライセンス」セクションの Copyright を `2019-2026` に更新する（`Wandbox LLC (Original Author)` と `Shiguredo Inc.` の 2 行とも）
- `README.md` の「システム条件」の対応 Sora バージョンの記述を `WebRTC SFU Sora 2025.2.0 以降` に修正する
- `SoraUnitySdkExamples/README.md` の「対応 Sora バージョン」も `WebRTC SFU Sora 2025.2.0 以降` に更新する

## 完了条件

- `README.md` の libwebrtc バッジのラベルが `150.7871`、リンク先が `branch-heads/7871` になっている
- `README.md` の「ライセンス」セクションの Copyright が `2019-2026` になっている（`Wandbox LLC (Original Author)` と `Shiguredo Inc.` の 2 行とも）
- `README.md` の「システム条件」の対応 Sora バージョンが `2025.2.0 以降` になっている
- `SoraUnitySdkExamples/README.md` の「対応 Sora バージョン」が `2025.2.0 以降` になっている
