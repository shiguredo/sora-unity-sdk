# HTTP Proxy 対応 Phase 2（OS 設定の自動参照）

- Created: 2026-09-10
- Completed: {YYYY-MM-DD}
- Branch: feature/add-http-proxy-phase2
- Polished: 2026-12-03

## 目的

Sora Unity SDK のプロキシ設定が未指定の場合に OS のプロキシ設定を自動参照し、手動設定なしでプロキシ経由の接続を可能にする。企業ネットワーク環境での設定コストを削減する。

## 現状

Phase 1 で `Sora.Config` からプロキシを手動指定できるが、OS のプロキシ設定は参照していない。

- `SoraUnitySdkExamples/Assets/SoraUnitySdk/Sora.cs` の `Sora.Config` が `ProxyUrl` / `ProxyUsername` / `ProxyPassword` / `ProxyAgent` を持つ
- `Sora.cs` の `Sora.Connect(Config)` が `cc.proxy_url` / `cc.proxy_username` / `cc.proxy_password` / `cc.proxy_agent` に設定し、ネイティブ側の `sora-cpp-sdk` の `SoraSignalingConfig` に渡す
- Unity SDK は Windows / macOS / Ubuntu / Android / iOS をサポートする（`README.md`）
- OS のプロキシ設定を読むコードは存在しない
- `sora-cpp-sdk` の `SoraSignalingConfig.proxy_url` が空の場合に OS のプロキシ設定を自動参照する仕組みはなく、プロキシは未指定なら適用されない

## 設計方針

- 変更対象は `SoraUnitySdkExamples/Assets/SoraUnitySdk/Sora.cs`、必要に応じて macOS / iOS 用のネイティブコード（`src/` 配下の C ABI と `.mm`、新規 `.mm` を追加する場合は `CMakeLists.txt`）、および `CHANGES.md`
- OS プロキシの読み取りは Unity 側（C# を主体とし、Apple 系プラットフォームはこのリポジトリのネイティブコード）で行う。`Sora.Connect(Config)` が `cc.proxy_url` を設定する箇所で、`config.ProxyUrl` が null または空文字列の場合に読み取った値を設定し、`Sora.Config` のフィールドは変更しない
- ネイティブの `sora-cpp-sdk` 側で OS プロキシを読む案は採用しない。対応する issue が `sora-cpp-sdk` に存在せず、全 SDK の挙動を変える設計判断と他リポジトリの作業が必要になるため、本 issue のスコープ外とする（必要になった場合は別 issue）
- プロキシの適用自体は Phase 1 と同じくネイティブの `sora-cpp-sdk` が担う。`SoraSignalingConfig.proxy_url` は `wss` の WebSocket シグナリングと ICE（TURN を含む）に適用される。`ws` の WebSocket シグナリングではプロキシは使われない（Phase 1 と同じ）
- OS プロキシの読み取り元はプラットフォームごとに次のとおり。`sora-cpp-sdk` は HTTP プロキシ (CONNECT) のみを扱うため、SOCKS プロキシは対象外とする
  - Windows: レジストリ `HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Internet Settings` の `ProxyEnable` / `ProxyServer`（WinINET のシステムプロキシ設定）。`ProxyEnable` が 0 または存在しない場合はプロキシなし。`ProxyServer` は `host:port` 形式のほか `http=host:port;https=host:port` のようなプロトコル別形式を取るため、`https=` を優先し、無ければ `http=`、どちらも無ければ `host:port` をそのまま使う。`socks=` しかない場合はプロキシなし。scheme が含まれる場合は取り除く
  - macOS / iOS: CFNetwork の `CFNetworkCopySystemProxySettings` が返す辞書の `HTTPEnable` / `HTTPProxy` / `HTTPPort` / `HTTPSEnable` / `HTTPSProxy` / `HTTPSPort`。有効フラグが 1 で host / port が揃っているものだけを使い、`HTTPSProxy` / `HTTPSPort` を優先し、無ければ `HTTPProxy` / `HTTPPort` を使う。PAC のみが有効で host / port が取れない場合はプロキシなし。Unity の C# からはプラットフォーム共通の API で取得できないため、このリポジトリのネイティブコード（C ABI）経由で取得する
  - Ubuntu: 環境変数 `http_proxy` / `https_proxy` / `all_proxy`（大文字小文字の両方を確認する）。値は URL 形式なので host / port を取り出し、`http://` / `https://` の scheme を持つものだけを使う（プロキシ自体の TLS は扱わず、`http://<host>:<port>` に組み立てる）。`https_proxy` を優先し、無ければ `http_proxy`、次に `all_proxy` を使う。`socks4://` / `socks5://` など HTTP 以外の scheme は対象外。userinfo (`user:password@`) がある場合は `cc.proxy_username` / `cc.proxy_password` に設定する（`Sora.Config` は変更しない）
  - Android: `ConnectivityManager.getDefaultProxy()` が返す `ProxyInfo` の host / port。`getDefaultProxy()` は追加の権限が不要。`getProxyForNetwork()` は `Network` を渡す必要があるため、通常は `getDefaultProxy()` を使う。PAC が設定されている場合や host / port が取れない場合はプロキシなし。Android の Wi-Fi プロキシ設定には認証情報の入力欄が無いため、ユーザー名・パスワードは取得できない
- 読み取った host / port は `http://<host>:<port>` 形式に組み立てて設定する（`SoraSignalingConfig.proxy_url` は URL 形式を期待する）。IPv6 アドレスの場合は host を `[ ]` で囲む
- 明示設定（`ProxyUrl` 非空）を優先し、未指定時のみ OS 設定にフォールバックする。`ProxyUrl` を指定せず `ProxyUsername` / `ProxyPassword` だけを指定した場合は、OS から読み取った host / port に対してその認証情報を使う。`ProxyUsername` / `ProxyPassword` が指定されている場合は、OS から読み取った認証情報より優先する
- OS のプロキシ設定が存在しない、または読み取れない場合は、プロキシなしで接続する（現在の既定の挙動を変えない）。読み取りに失敗した場合は例外を捕捉してプロキシなしにフォールバックする
- `ProxyOverride`（Windows のバイパスリスト）、macOS の `ExceptionsList`、Ubuntu の `no_proxy` は、`sora-cpp-sdk` の `proxy_url` にバイパス指定が無いため考慮しない
- PAC ファイルの自動解決は本 issue のスコープ外とし、別 issue とする（JavaScript エンジンが必要）

## 完了条件

- `Config.ProxyUrl` が null または空で、OS の有効な HTTP プロキシ設定が存在する環境（Windows / macOS / Ubuntu）で、`wss` の WebSocket シグナリングと TURN を含む ICE がプロキシ経由で接続できること
- Android / iOS では、OS から読み取った host / port（認証情報を含まない）のプロキシを使って、`wss` の WebSocket シグナリングと TURN を含む ICE が接続できること。OS から認証情報を取得できないプラットフォーム（Windows / macOS / iOS / Android）で認証付きプロキシを利用する場合は、`ProxyUsername` / `ProxyPassword` を指定すること。OS の host / port を使う場合は `Config.ProxyUrl` は空のままにし、`Config.ProxyUrl` を指定した場合は OS の設定を使わず `Config.ProxyUrl` と `Config.ProxyUsername` / `Config.ProxyPassword` を使うこと
- Ubuntu では、環境変数の userinfo を認証情報として使えること。`ProxyUsername` / `ProxyPassword` を指定した場合は、そちらが優先されること
- `Config.ProxyUrl` を指定した場合は従来どおり明示設定が優先され、Phase 1 の挙動が変わらないこと
- `Config.ProxyUrl` が null または空かつ OS の有効なプロキシ設定が存在しない環境では、プロキシなしで接続する（Phase 1 と同じ挙動）。PAC のみが設定されている場合、SOCKS プロキシのみが設定されている場合、読み取りに失敗した場合もプロキシなしで接続すること
- `CHANGES.md` の `## develop` に `[ADD]` エントリを追記すること
