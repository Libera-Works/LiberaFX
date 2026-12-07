# 用語の決まり（Terminology）

- Status: 2026-12-07 合意。UI・ドキュメント・翻訳はこの表に合わせる。
- この表の §2 以降は画面に出る文字列の決まり。コードの型名・ファイル形式の ID は変えない。
- 迷ったら、この表を先に直してから UI とドキュメントを直す。

## 1. 製品名

| 使う | 使わない | メモ |
| --- | --- | --- |
| **LIBERA FX**（文中で小文字にするときは Libera FX） | LIBERA FX、Libera FX | 画面・ドキュメント・翻訳・インストーラーの表示名。ラテン語・イタリア語の「自由な」から。 |

コード・ファイル名・リポジトリも Libera にそろえる: C# は `LiberaFx`、C++ / DLL は `liberafx` / `libera_*`、
環境変数は `LIBERAFX_*`、MCP ツールは `libera_*`、UE プラグインは `LiberaRuntimeForUnreal`、
リポジトリは `Libera-Works/LiberaFX`（2026-12-07 に `Libra*` から改名）。
過去のリリースノートにある配布ファイル名（`LibraForGodot-…` など）は、実在するダウンロード先なので変えない。

## 2. グラフと画面

ファイルを開くと、最上位はカード画面（ルート）。タブはなく、カードの「グラフを編集」/ "Edit Graph" で中に入り、パンくずで戻る。
カードの名前と、パンくずに出るグラフの名前は次のとおり。

| 使う | 意味 | 使わない |
| --- | --- | --- |
| **Effect Graph** | エフェクトのノードを編集する画面（どう見せるか）。 | Effect（単独）、effect graph、Effect グラフ |
| **World Field**（グラフ） | World Field を集める・公開するグラフ。ルートの左上のカード。 | Field Graph、Field（単独）、Field グラフ |
| **World Topology**（グラフ） | World Field から点とつながりを作るグラフ。ルートの左下のカード。 | Topology Graph（ルートのもの）、Topology グラフ |
| **Local Field**（画面） | エフェクトの中の Field（フルイド、Flow Map Field）をスコープごとに並べる画面。Effect Graph カードの中のカードから入る。 | Field Graph |
| **Topology Graph** | パーティクル（CPU / GPU）の Flow から入る、そのパーティクルの Local Topology を作るグラフ。 | Topology DAG、Local Topology（画面名として）、Topology グラフ |
| **Flow** | GPU パーティクルや手続きリソースの処理段階を並べる画面。 | フロー（UI ラベルとして） |
| **Render Graph** | 描画の段取りを決めるグラフ。 | レンダーグラフ、描画グラフ |

## 3. Field と Topology

Field と Topology は、それぞれ **World** と **Local** に分ける。単に「Field」「Topology」と書くときは総称。

| 使う | 意味 | 今のノード・UI |
| --- | --- | --- |
| **Local Field** | 同じエフェクトの中だけで読む Field。提供元が出し、同じスコープか下位スコープの GPU パーティクルが読む（兄弟・子のものは読まない）。 | Fluid 2D / Fluid 3D の出力、Flow Map Field（テクスチャ、コンパイル時に Flow Map リソースへ変換）、GPU パーティクルの Local Field カード、Sample Field、Field Inside |
| **World Field** | タグを使って、世界のすべての Libera エフェクトと共有する Field。 | World Field グラフの Collect Libera Particles / Publish Attractor / Collect Libera Fields、Effect Graph の World Field ノード |
| **Local Topology** | このエフェクト自身の点（CPU / GPU パーティクル、Ribbon Point List / History）から作るトポロジー。 | パーティクルの Topology Graph（旧 Topology DAG）。ルートの World Topology グラフには持たない |
| **World Topology** | 世界から集めた点で作るトポロジー。 | World Topology グラフの Source（記憶する World Field の名前）、リボンの形で集める World Field |

画面: World Field と World Topology はルートのカード、Local Field は Effect Graph カードの中のカード、Local Topology は各パーティクルの Topology Graph で編集する。

## 4. 役割の名前

| 使う | 意味 | 使わない |
| --- | --- | --- |
| **提供元（Provider）** | 同じスコープの中に出力（Local Field、表示色など）を出す側。例: Fluid 2D。 | 生成元、ソース（この意味で） |
| **提供出力（Provided output）** | 提供元が同じスコープの描画やパーティクルに渡す出力。 | 生成出力、Generated output |
| **公開元（Publisher）** | タグを付けて World Field に出す側。 | 発生源、ソース（この意味で） |
| **ソース（Source）** | Topology Graph の入力ノードと、その点の出どころ。 | — |
| **発生源** | Fluid の注入点（煙・水を足す場所）だけに使う。 | パーティクルの Emitter の意味で使わない |

## 5. Spawn とインスタンス

| 使う | 意味 |
| --- | --- |
| **Spawn** | パーティクルの初期化（CPU パーティクルの Spawn グラフ、GPU パーティクルの Spawn）。 |
| **インスタンスを作る** | Spawnable Group が、動いているコピー（インスタンス）を作ること。文章では「Spawn する」と書かない。 |
| **Spawnable Group** / **Graph Group** | Group の種類。ノード名・型名なので英語。 |

ノード名やピン名に残っている Spawn（Spawnable Group の Spawn ピンなど）は、UI の直しでまとめて見直す。

## 6. 日本語の表記

| 使う | 使わない | メモ |
| --- | --- | --- |
| パーティクル | 粒子 | |
| パラメーター | パラメータ | |
| テクスチャ | テクスチャー | |
| リソース | 資源 | |
| Group | グループ | Group Node、Spawnable Group、Graph Group |
| Emitter | エミッター | |
| Signal | シグナル | |
| Topology | トポロジー、トポロジ | |
| ピン | ポート（ノードの接続口として） | Group の外へ出すものだけ **公開ポート**。ネットワークの「ポート番号」「MCP ポート」はそのまま。 |

英語の言葉と日本語の間には半角スペースを入れる（例: 「Group を開く」「Signal は」）。
