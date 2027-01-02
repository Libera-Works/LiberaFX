# World Layers — Field / Topology / Effect と Libera 中間シェーダー

- Status: 設計合意（2026-12-06）。未実装。
- 関連 Issue: #82（Field）、#84（Ribbon を介した空間的 Particle 相互作用）、#81 / #83（Topology）、#68（GPU リソース宣言）、#94（Render Graph）
- 前提文書: [field-core.md](field-core.md)（M1–M3 は完了。この文書はその上に作る）、[ribbon-driven-spatial-particle-interaction.md](ribbon-driven-spatial-particle-interaction.md)

この文書は設計の記録であり、実装の完了を意味しない。各項目は実装と検証の証拠を確認してから完了にする。

---

## 0. 目指す表現

エフェクトは、空間のどこに置かれていても、アクター同士のように互いに反応できるべきである。カットシーンとして作り込むのではなく、リアルタイムに双方向で反応させたい。

- **気を集めるクリスタル:** 中央にクリスタルのエフェクトがある。周囲のアクターがまとうオーラのパーティクルだけが、クリスタルへ吸い寄せられる。クリスタルは、集まってきた気の量に応じて大きく光る。
- **飲み込む力場:** 力場が周囲のパーティクルや描画を飲み込む。飲み込まれるものすべてが、接続線（リボン）を引きながら中心へ吸い込まれる。
- **プラズマボール:** 手をかざすと、中心から手へ稲妻が走る。
- **Ribbon の近くの粒子が発光する**（#84、M3 で CPU 版は実現済み）。

## 1. 決定事項（2026-12-06 合意）

1. **Field は Libera 全体の層にする。** Field はエフェクトの中だけでなく、Libera System が読み込んでいるすべてのエフェクトをまたぐ。
2. **Field のライブラリファイル（別ファイル）は作らない。** ファイルと版の管理が増え、複雑になるため。エフェクトをまたぐ共有は、タグによる自動マージで行う。
3. **公開と収集の両方を持つ。**
   - 公開: エフェクトが Field をタグ付きで世界に出す。
   - 収集: システムが用意するカテゴリノード（All Libera Particles / Draws / Ribbons / Fields）で、タグ条件に合うものを自動で集める。
4. **タグは UE の Gameplay Tag 方式にする。** 複数付けられ、ドット区切りの親子関係を持つ。エフェクトのファイルにも、個々のノードにも付けられる。タグはコアとプロジェクトのタグ一覧（JSON）から選び、手入力はしない（§3）。
5. **1 つのファイルは 3 つのグラフを持つ。** Field Graph / Topology Graph / Effect Graph。新規作成では 3 枚のカードを矢印なしで横に並べ、どこから作り始めるかを選ぶ。
   - 2026-12-07 改訂: タブと新規作成のカードをやめ、ファイルの最上位をカード画面にした。左に World Field ↓ World Topology、右に縦長の Effect Graph カード（中に Local Field カード）を置き、データの流れを矢印で示す。カードの「グラフを編集」で入り、パンくずのファイル名で戻る。何もないところをクリックすると Inspector にエフェクトのタグが出る。画面上の名前は Field Graph → World Field、ルートの Topology Graph → World Topology（Topology Graph はパーティクルの Flow から入る画面の名前にする）。
6. **Effect Graph で使える Field と Topology は、そのファイルの Field Graph / Topology Graph で足したものだけ。** エフェクトが世界と何をやり取りするかを明示するため。
7. **Topology は独立した層にする。** パーティクルシステムの持ち物ではなく「ID の安定した点の集まりに対する規則」とする。リボン、稲妻などの描画は、どこから来たトポロジーでも描ける。
8. **GPU から CPU への読み戻しは、明示的に選んだときだけ許可する。** 条件は 3 つ: 非同期のみ、GPU 上で縮めてから読む、エディターでバッジ表示する。CPU から GPU へのアップロードは常に許可する。
9. **最初の試作は CPU パーティクル同士（読み戻しなし）で作る。** GPU 版と読み戻しはその後に足す。
10. **エンジンごとのシェーダーの手書きをやめる。** Libera 中間シェーダー（HLSL + 薄い互換層）を 1 回書き、各エンジン向けに変換する。変換器は差し替え可能にする（§9）。
11. **使わなければコストはゼロ。** Field Graph / Topology Graph が空のエフェクトは、今まで通りの処理だけで動く。登録簿の索引、過去点バッファ、読み戻しは、それを問い合わせるエフェクトが 1 つでも読み込まれたときにだけ作る。使う場合も、上限と診断、エディターでのコスト表示（ソース数、索引のサイズ、読み戻しの量）で重さが見えるようにする。
12. **Field に書き込める。** 「このあたりだけ風が強い」「風を起こすエフェクトが力を足す」「爆発」を、タグ付きの Field の公開と、順番に依存しない合成で表す。送り先は Libera のエフェクトと、エンジンの物理世界から選べる（§4.6、§8）。
13. **カリングは Libera のコアが自動で行い、作る人には見せない。** 描画に使うトポロジーの区切りを、カリングの単位として使う（§12）。
14. 破壊的変更は許容する（prerelease）。Unreal を先行する。エンジンのビルド・起動・テストは事前にユーザーへ確認する。

## 2. 全体像

```
Libera System（ワールドに 1 つ。ネイティブ。エンジンはグルーだけ書く）
 ├─ 登録簿:   読み込まれた全エフェクトの描画・パーティクル・Field（タグ付き）
 ├─ 空間索引: 誰かが問い合わせているカテゴリだけ作る
 ├─ 過去点バッファ: ルートの Trail が有効なときだけ作る（§6）
 └─ フレーム開始時の状態（スナップショット）
        ↑ 公開 / 収集
 ┌──────────────┐ ┌──────────────┐ ┌──────────────┐
 │ Field Graph  │ │Topology Graph│ │ Effect Graph │   ← 1 つの .lfxproj の中
 └──────────────┘ └──────────────┘ └──────────────┘
```

3 つのグラフの間のデータの流れは一方通行ではない（Effect のパーティクルが Field に集められ、Field が集めたものから Topology を作り、Topology を Effect で描く）。循環しないのは、**読むのは常にフレーム開始時の状態**という決まりによる。遅れは 1 フレーム。

## 3. タグ

```
Ki.Blue      Ki.Green      Element.Fire      Team.Ally
```

- **書式:** ドット区切りの文字列。`Ki` は `Ki.Blue` と `Ki.Green` の親。
- **付ける場所:** エフェクトのファイル（中の全ソースに付く）と個々のノード（CPU / GPU パーティクル、描画ノード）。実際に効くタグは両者の和。
- **エンジンから足す:** 将来、スポーン時にエンジンからタグを足せる口を用意する（例: UE のアクターの Gameplay Tag Container をそのまま渡す）。書式が同じなので変換は要らない。
- **問い合わせ:** 「いずれかを含む」「すべてを含む」「これを除く」。親タグはすべての子に一致する。

### 3.1 タグ一覧（打ち間違いを防ぐ）

タグをただの文字列にすると、打ち間違いやコピー時に混ざった空白で、気づかないまま一致しなくなる。そこで、タグは一覧から選ぶ。

```
Editor/Assets/Tags/Core.tags.json     Libera が同梱するタグ（例: Libera.Wind、Libera.Heat）
<グループライブラリのフォルダー>/Project.tags.json  プロジェクトが足すタグ
        ↓ ツール起動時と設定の再読み込み時にマージ
エディター内のタグ一覧（木構造）
```

- **マージ:** 和集合にする。同じタグが両方にあっても 1 つとして扱う。説明文が食い違う場合はプロジェクト側を使う。
- **書式の検査:** 各段は英数字と `_` のみ、段の区切りは `.`、空白や空の段は不可。不正な行は、ファイル名と行番号つきの診断にする。
- **選ぶ画面:** UE の Tag Container と同じく、木構造のチェックボックスで選ぶ。検索欄で絞り込める。親にチェックを付けると親タグそのものが付く（子をすべて付けるのではない。問い合わせでは親が子に一致する）。
- **新しいタグ:** 画面の「タグを追加」から入れると、プロジェクトのタグ一覧（JSON）に書き込まれる。入力欄でも書式を検査する。
- **一覧にないタグを持つファイル:** 読み込み時に消さない。赤く表示して診断を出し、「プロジェクトの一覧に追加」か「別のタグに置き換え」を選べるようにする。
- **名前の変更:** プロジェクトのタグ一覧に「旧名 → 新名」の転送を書ける（UE の Gameplay Tag Redirect と同じ）。読み込み時に置き換え、保存時に新名で書く。
- **パッケージとランタイム:** パッケージにはタグの文字列表と親子関係を焼き込む。エンジン側はタグ一覧のファイルを知らなくてよい。エンジンから足すタグは、文字列で照合する。
- **MCP:** タグ一覧の取得と、一覧にあるタグの付け外しだけを許す。一覧にないタグは付けられない。
- **将来:** UE の `DefaultGameplayTags.ini` をプロジェクトのタグ一覧に取り込む機能。

## 4. Field Graph

Field の種類（Primitive / Composite / Procedural / Derived / Simulation。ワイヤで合成する Composite、式の Procedural、線から作る Derived、自分で動く Simulation）は [field-kinds.md](field-kinds.md)。

同じ種類（Simulation と Collect 系を除く）は、スコープ（ルートと Spawnable Group）ごとの **Local Field グラフ** にタグ無しで置ける。エフェクトの中だけで、自分と下のスコープが名前で読む（#120、[field-kinds.md](field-kinds.md) §10）。

### 4.1 Field は「位置を渡すと値が返る関数」

中身の保持形式に関係なく、Effect Graph からは同じ形で見える。

| 中身の種類 | 例 | 返せる値 |
|---|---|---|
| グリッド | Fluid 2D、テクスチャ、深度バッファ | 各チャンネル（速度、密度、圧力 …）、勾配 |
| 形の集まり | パーティクル、リボン、モデル描画、外部形状 | 近接セット（§5.2） |
| 数式 | 球、箱、吸引点 | 力、影響度 |

Fluid 2D は Field Graph 専用のノードになる（Effect Graph には置かない）。M1 の Field 契約（semantic / valueType / unit / sampling / outOfBounds / time / backend / provider）はそのまま使う。

### 4.2 Field の構成と画面

```
◇ Pull                     [CPU] [GPU]     公開タグ: Crystal
  レイヤー
    [収集] All Libera Particles (Ki)   加算
    [入力] 自分のリボン                最大
    [内蔵] 吸引点                     加算
  出力
    ☑ Force  ☑ Influence  ☐ Density
  記憶: 入った時刻・入った順（§4.5）
  消える時間: 0.5 秒
```

- **レイヤーのソースは 3 種類:**
  - 入力: 同じファイルのものを明示的につなぐ。
  - 収集: カテゴリノードとタグ条件で自動的に集める。
  - 内蔵: 球、箱、テクスチャ、吸引点など。
- **合成:** レイヤーごとに加算、最大、掛け算などを選ぶ。
- **出力:** 公開するチャンネルを選ぶ。既定は合成後の最終結果。個々のレイヤーを出したい場合だけ、そのレイヤーの出力にチェックする。フローマップのように速度だけを出すこともできる。
- **公開:** 公開タグを付けると世界に出る。付けなければ、このファイルの中だけで使う Field になる。
- **プレビュー:** Field Graph のプレビューには、代役のソース（他のエフェクトのファイルを読み込む、または簡単な形を置く）を配置できる。ひとつのファイルを開いただけでも、収集の挙動を確認できるようにする。

### 4.3 収集のルール

1. **自分自身は含めない:** 既定で、読む側のエフェクトのインスタンス自身を除く。含めたい場合だけ明示する。
2. **フレーム開始時の状態を読む:** 実行順に関係なく結果が決まり、循環しない（M3 と同じ方式）。
3. **上限:** Field ごとに最大ソース数、セグメント数、半径を持つ。超えたら診断を出す。空間索引で半径内だけを見る（M3 の `field::PolylineIndex` を拡張する）。
4. **対象は Libera が管理するもの:** Libera のエフェクトのソースと、エンジンのグルーが渡す外部形状（§8）だけ。
5. **必要なものだけ作る:** Field Graph に書かれたカテゴリとタグだけを、ランタイムは読み込み時に知る。誰も問い合わせないカテゴリの索引は作らない。

### 4.4 ライフタイム

- 公開した Field は、持ち主のエフェクトのインスタンスが生きている間だけ有効。
- エフェクトが停止されると、Field は「消える時間」をかけて 0 まで弱まってから消える。エフェクトはそれまで残る（パーティクルが消え切るまで残るのと同じ）。
- パラメーターでオン・オフできる（例: 溜め始めたらオン）。Field の年齢はオンになってから数える。
- 集めたものが死ぬと、次のフレームから外れる。
- 同じエフェクトが複数あれば、それぞれが自分の Field を公開する。読む側でタグで集めて合成する（加算、最大、最寄り）。

### 4.5 Field の記憶

時間の経過に反応するために、Field は記憶を持てる。

- **Field 自身:** 年齢と強さのカーブ。チャンネルとして公開できる。
- **集めたものごと:** ID ごとに、入った時刻と入った順。範囲から出て一定時間たつと忘れる。
- **ID:** 「エフェクトのインスタンス + システム + パーティクル ID（またはノード ID）」で区別する。
- 記憶はインスタンスごとに持ち、エフェクトが消えると一緒に消える。

### 4.6 Field への書き込み

世界の風を 1 つのデータとして持つのではなく、同じタグの Field をみんなで足し合わせたものを「世界の風」とする。

```
世界の風 = Σ All Libera Fields (tag: Wind)  ← 読む側で合成
  ├─ 背景の風            （常に弱く吹く）
  ├─ このあたりだけ強風   （箱の形・ずっと）
  ├─ 竜巻エフェクト       （渦・生きている間）
  └─ 爆発                （球・一瞬で減衰）
```

- **書き込み = 公開:** 風を起こすエフェクトは、自分の Field を `Wind` タグで公開する。「このあたりだけ強風」は、箱の形の Field を公開するだけで作れる。
- **時間の形:** 一瞬（衝撃）/ 減衰しながら / ずっと。
- **合成は順番に依存しないものだけ:** 加算、最大、最小。書き込みは次のフレームの開始時に反映するので、誰が先に書いても結果が同じになる。
- **残る風（共有グリッド）:** 爆発の後もしばらく空気が渦巻く表現のために、Libera System が共有のグリッドを持ち、書き込みを溜めて減衰と流れを計算する。誰かが読んでいるときだけ作る。Fluid 2D / Fluid 3D はピン Pushed by で Field 1 つの Force を読み、残る風も Collect Libera Fields 経由で流体を押す（爆風で煙が渦を巻く。2026-12-08 に 3 エンジンで完了、サンプル `FluidSmoke`、以前は `FluidWind`）。
- **送り先:** 書き込みノードごとに選ぶ。

```
◇ Blast   球・半径 5m・減衰 0.3 秒
  送り先
    ☑ Libera のエフェクト   タグ: Wind     ← エフェクトにだけ作用させる
    ☑ エンジンの物理                      ← 物理世界にも入れる（§8）
```

  - Libera のエフェクト: Field に書くだけで、エンジンには何も送らない。タグで反応させるエフェクトを絞れる（煙と火花は揺らし、魔法陣は揺らさない）。
  - エンジンの物理: グルーに物理イベントを送る（§8）。
- **CPU と GPU:** エフェクト単位の書き込み（パラメーターやスポーンが起点）は CPU で発生するので、物理へそのまま送れる。GPU パーティクル 1 粒ずつが物理に力をかける場合は、条件付き読み戻しのルールを適用する。

**実装（2026-12-08、全エンジン）:**

- ノードは **Primitive Field**（旧 Publish Field / Publish Attractor、`WorldFieldPublishAttractor`。カプセル・Shell・Growth・Delay は [field-kinds.md](field-kinds.md)）。形 `coreShape`（0 点、1 箱 = `extent` の半分の大きさ、エフェクトと一緒に回る）、押し方 `forceMode`（0 中心へ、1 `direction` の向き = 風、2 `direction` を軸に渦）、時間の形 `timeShape`（0 ずっと、1 `duration` 秒の一瞬、2 `duration` 秒かけて 1 → 0）、`physics`（送り先にエンジンの物理を足す）、`linger`（残る風の秒数）。強さは芯の外へ Radius 離れると 0 になる。時間はエフェクトの年齢（子は子の開始から）で数え、公開だけのエフェクトは `publishesFields` が真の間は自動で終わらない。
- 合成は Collect Libera Fields の `combine`: 0 加算（Influence は最大）、1 最大、2 最小。最大 / 最小は weight × |strength| がいちばん大きい / 小さい Field 1 つだけを使う。どれも順番に依存しない。
- 送り先「エンジンの物理」は物理イベント（§8 の 3）。一瞬の形は Field ごとに 1 回だけ衝撃を送り（時間が戻ると送り直す）、ずっと / 減衰は毎フレーム加速度を送る。
- 残る風（`LbWorldFieldLinger.cpp`）: EffectWorld が 1 m のセルの疎なグリッドを持つ（キーはタグの組 + セルの座標）。Linger が正の Field は、吹いている間、届く範囲のセルを約 0.1 秒で自分の押す力に寄せ、そのセルはそのフレームは弱まらない。通り過ぎた後は e^{-dt / Linger} で弱まり、隣の 6 セルへ広がる（1 ステップに最大 1/6）。ほぼ 0 のセルは消す。Collect Libera Fields は、タグが合うセルを密なブロック（各軸最大 64 セル、65,536 セル）にして Force に 3 線形補間で足す。風がブロックより広く散らばっているときは、読む側のいる所（その Field Layer の行列の位置）を中心に切り出す（3 軸とも長ければ各軸 40 セル。#406。前は風のいちばん低い角から切り出していて、離れた 2 つ目の風が消えた）。GPU ではブロックを Field の見出しの 20 語目から読む。エンジンの問い合わせ（Receiver）も足す。1 つの Field が触れるセルが 32,768 を超えると残さない。
  - 持ち方（#298）: セルは x 方向 16 個ずつの行にまとめ、行を（タグの組, z, y, x）の順に並べた配列で持つ（ハッシュ表は使わない）。1 ステップは並んだ行を 1 回なめるだけで、隣の行は 7 つの位置を並行に進めて見つける。毎フレームの確保はない。隣からの足し算の順番は「自分、−x、+x、−y、+y、−z、+z」に決めてあるので、標準ライブラリやプラットフォームが違っても同じビットになる。
- 単独で advance するホスト（プレビュー）も自分の残る風のグリッドを持つ（`selfLinger`。最初のフレームで空にする）。
- まだ無いもの: 読む人がいるときだけグリッドを作ること（今は Linger の Field があれば作る）、Fluid 2D への書き込み、流れ（移流）の計算。

## 5. Effect Graph から使う

### 5.1 ノード

Add Node ▸ Field ▸ ◇ Pull、Add Node ▸ Topology ▸ ◆ Plasma で置く。Field Graph / Topology Graph で足したものだけが出る。

- **入力:** Position（未接続なら自分の位置）、必要なら Radius の上書き。
- **出力:** Field Graph でチェックしたチャンネルがそのままピンになる。

### 5.2 近接セット（形の集まりの標準出力）

| ピン | 意味 |
|---|---|
| Influence | 0〜1 の影響度（減衰カーブ適用済み） |
| Inside | 範囲内か |
| Distance | 最寄りの点までの距離 |
| Direction | 最寄りの点への向き |
| Nearest Point | 最寄りの点の位置 |
| Along | リボンに沿った位置（0〜1） |
| Tangent | リボンの向き |
| Captured / Time Since Captured / Capture Order | Field の記憶がある場合 |

- 既定では Influence / Distance / Direction だけを表示し、残りは「すべて表示」で出す。
- M3 の `CpuParticleRibbonField`（Inside / Influence / Distance / Along）は、この近接セットに吸収する。

### 5.3 使える・使えないの自動判定

Field / Topology の対応範囲は、使っているソースの対応範囲の共通部分として自動で決まる。手では設定しない。

| ソース | CPU | GPU | 空間 |
|---|---|---|---|
| CPU パーティクル、手で置いた点 | ✓ | ✓（アップロード） | ワールド |
| GPU パーティクル、Fluid | △ 読み戻し（2〜3 フレーム遅れ） | ✓ | ワールド |
| 深度バッファ | ✕ | ✓ | スクリーン（画面外は無効） |
| 外部形状（物理） | ✓ | ✓（アップロード） | ワールド |

持つ情報: Backend（CPU / GPU / 両方）、読み戻しの有無、遅れフレーム数、空間（ワールド / スクリーン）。Add Node では、そのグラフで使えないものを灰色にして理由を表示する。

## 6. Topology Graph（ルート）

### 6.1 点の出どころとつなぎ方

```
◆ Plasma                        [CPU] [GPU]
  点の出どころ
    ・パーティクルシステム（CPU / GPU）
    ・Field が集めたもの
    ・手で置いた点（今の Ribbon Point List）
    ・位置の履歴（今の Ribbon Point History）
    ・エンジンのソケット（ボーン、アクター）     ※後の段階
  つなぎ方
    ・生まれた順 / Trail（過去点）
    ・最寄り k 個 / 中心から放射状
    ・手でつなぐ / Merge / Filter / ShortestPath / NeighborPropagation
  出力: 点（位置・ID・属性・年齢）＋ 線 / 帯 / 面
```

点を作るもの（Point List / Point History / パーティクルシステム）は Effect グラフに置いたまま、配線もそこで行う（2026-12-06 決定）。Topology グラフは、それらを **Source 名** で選び（Source ノード）、規則を足し、**Topology Output** で ◆名前を付ける。Effect グラフの Ribbon Draw は ◆名前を選んで描く（World Field が Field を名前で読むのと同じ形）。Topology グラフに値や計算のノードは置かない。

### 6.2 グラフの種類ごとの制限と、性質の照合

今のトポロジーのグラフ（`Editor/Models/Graph/ParticleTopologyGraph.cs`）は持ち主のパーティクルシステムのパラメーターとして保存され、点の出どころは暗黙で「自分」である。ルートでは出どころが複数あるので、ソースのノードを明示する。画面は同じものを使い、置けるノードを制限する。

| | パーティクルのトポロジー | ルートのトポロジー |
|---|---|---|
| ソース | 「自分」ノード（固定、削除不可。見た目をそろえるために表示する） | 上記のソースから選ぶ |
| 規則 | 共通 | 共通 |

規則が必要とする性質と、ソースが持つ性質を照合する。

| 規則 | 必要なもの | パーティクル | Field が集めたもの | 手で置いた点 |
|---|---|---|---|---|
| Trail | 履歴 | ✓ | ✓（共有バッファ、§6.3） | ✓（動いた場合） |
| Chain | 順番 | 生まれた順 | 入った順 | 置いた順 |
| Spatial / 最寄り | 位置 | ✓ | ✓ | ✓ |
| 補間・属性 | 安定した ID | ✓ | ✓ | ✓ |

この制限は、エディターの表示だけでなく、読み込み時の検証、コピー＆ペースト、MCP からの編集で必ずかける。同じ仕組み（グラフの種類ごとに置けるノードを決め、性質を照合する）を Field Graph と Effect Graph にも使う。

### 6.3 共有の過去点バッファとルートの Trail

> #654 で決めた形は [shared-trail.md](shared-trail.md)。新しいバッファは作らず、置いたままのエフェクトの Field と Trail が過去点を持つ。下は最初の案。

- **必要なときだけ作る:** ルートの Trail が 1 つでも有効なときに、そのタグ条件に当てはまるソースだけを記録する。
- **重複させない:** 同じソースは 1 本だけ記録する。長さは要求された中で最大のもの。
- **記録:** フレーム開始時の状態を 1 つずつ追加する。間隔は「毎フレーム」「k フレームごと」「一定距離ごと」から選ぶ。点の間は描画側でスプライン補間する。
- **パーティクル以外も記録できる:** モデル描画やソケットの位置履歴から、剣やアクターの軌跡を作れる。
- **持ち主:** バッファはエフェクトではなく Libera System が持つ。持ち主のエフェクトが消えても、尾が縮み切るまで残る。
- **整理:** 今のパーティクルの Trail の中身も、この共有バッファに寄せる。

点ごとに時間の情報を持たせ、ぱっと出る・ぱっと消えるのを防ぐ。

| 情報 | 意味 |
|---|---|
| Age | 記録されてからの時間 |
| Along | 頭 0 → 尾 1 |
| Life Ratio | 記録した瞬間の元パーティクルの寿命の割合（寿命のないソースは持ち主のエフェクトの寿命で代わりにする） |
| Presence | トレイル全体の存在感（0→1 で出現、1→0 で消滅） |

| 場面 | 振る舞い |
|---|---|
| 新しく集められた | 1 点から伸びる。Presence が 0 から上がる |
| 他のエフェクトがすでに記録していたソースを途中から読む | 読む側ごとに「見え始めた時刻」を覚え、それより前の点は見せない |
| 元のパーティクルが死んだ / 範囲外に出た / タグ条件から外れた | 新しい点を足すのをやめ、尾が縮みながら Presence が 0 へ下がる |
| 上限を超えた | 古いもの・遠いものから順にフェードアウトさせる |

既定値（幅は Along で細く、透明度は Age と Presence で薄く、出現・消滅 0.2 秒）を入れておき、リボンにつないだだけできれいに見えるようにする。

### 6.4 Field のトポロジー

Field が集めたものは点の集まりなので、ルートの Topology Graph で「Field が集めたもの」をソースにすれば Field のトポロジーになる。新しい仕組みは要らない。

- 中心への線、入った順につなぐ線、集めたもの同士の最寄りの線を作れる。
- フレーム開始時の状態から作る。他のエフェクトからは読み取り専用。
- **役割分担:** Field は「きっかけ」（捕まった）、パーティクルのトポロジーは「広がり」（隣接を通して隣へ伝わる）を担う。

## 7. 描画はすべて「トポロジーを描くもの」

| 描画 | トポロジーをどう描くか |
|---|---|
| リボン | 線を帯にする（帯を並べれば面にもなる） |
| 稲妻 | 線に沿って枝分かれしながら走らせる |
| パーティクル | 点ごとに描く |

- 今の Ribbon は、すでに点の集まり（ポートの型 `RibbonPoints`）を Point List / Point History から受け取って描いている。これをトポロジーの型に置き換え、Point List / Point History はトポロジーのソースにする。
- パーティクルのリボン（今は `ParticleTopologySettings` の中のリボンの設定と `RibbonRendererId`）は、「どこから来たトポロジーでも描けるリボン 1 つ」にまとめる。
- パーティクル間の補間は描画側でトポロジーの線をスプライン補間して行う。点の出どころに関係なく同じ品質になる。

## 8. 物理エンジンとの統合

各物理エンジン（Chaos、PhysX、Jolt、Godot Physics …）を Libera のコアに直接つながない。グルーに向きの決まった 3 つの口だけを用意する。

1. **外部ソース（エンジン → Libera）:** グルーが毎フレーム、タグ付きの基本形状（球、カプセル、箱、ハイトフィールド）と速度を Libera System に渡す。Field Graph では `All External Shapes (tag: …)` として収集する。
   - 最初は **Libera Field Source コンポーネント**（アクターに付けると、球やカプセルをタグ付きで渡す）で作る。物理エンジンを一切使わない。プラズマボールの「手」はこれで作れる。
   - UE ではアクターの Gameplay Tag やコリジョンチャンネルを Libera のタグに変換する。
2. **Field の問い合わせ（Libera → エンジン、続く力）:** グルーから CPU で「この位置の Field `Wind` の値」を問い合わせる。剛体への力の適用はエンジン側のコードで行う。
   - 問い合わせるのは **Libera Field Receiver コンポーネント**を付けた剛体だけにする。全剛体に毎フレーム問い合わせると重いため。
   - GPU の Field を使う場合は、条件付き読み戻しのルールを適用する。
3. **物理イベント（Libera → エンジン、一瞬の力）:** 爆発などの書き込みで「エンジンの物理」が選ばれていると、Libera はグルーに位置・半径・強さ・減衰を送る。グルーは各エンジンの標準の関数を呼ぶ（UE: `AddRadialImpulse`、Unity: `Rigidbody.AddExplosionForce`、Godot: `apply_impulse`）。

**エンジンが持つ GPU の場:** UE の Global Distance Field、Godot の Collision SDF、深度バッファなどを「エンジン提供の GPU Field」として扱う。GPU パーティクルが CPU を通らずに世界と衝突できる。

新しい物理エンジンへの対応は、形状を渡すコード、問い合わせを呼ぶコード、物理イベントを受けるコードを書くだけで済む。

| 段階 | 内容 | 難しさ |
|---|---|---|
| W7a | Libera Field Source コンポーネント | 易しい（物理エンジンを使わない）。Unreal / Unity / Godot で完了（2026-12-08） |
| #100 | Actor Field（形ごとの強さ・Channels・ボーン・Enabled・無視するエフェクト・Push Around） | 3 エンジンで完了。保証と実行の分担は [actor-field.md](actor-field.md) |
| W7b | Field の問い合わせ、Receiver コンポーネント、物理イベント | 易しい。Unreal / Unity / Godot で完了（2026-12-08） |
| W7c | 深度バッファの Field | 中くらい（UE の描画パスに入り込む）。Unreal / Unity / Godot で完了（2026-12-08、下記） |
| W7d | コリジョン形状の自動収集 | 難しい（物理エンジンごとに違う）。後回し |
| W7e | UE の Global Distance Field | 難しい（エンジン内部の API に依存し、バージョンで変わりやすい。プラグインから正式に使えるかは要調査）。後回し |

気を集めるクリスタルとプラズマボールは W7a と W7b だけで作れる。

**W7a / W7b のグルー（2026-12-08）:**

- コア: `EffectWorld::setExternalShape` / `removeExternalShape`（球 = extent.x 半径、カプセル = extent.x 半径と axes[2] に沿った extent.z の半分の長さ、箱）、`queryFields`（Collect Libera Fields と同じ合成と残る風）、`physicsEvents`。C ABI は `libera_effect_world_set_external_shape` / `_remove_external_shape` / `_query_fields` / `_physics_events`。座標はホストの CoordinateBasis で変換し、長さと強さは unitsPerMetre を掛ける。
- **物理の押し（#647）**: 力はエンジンに「力」として渡さない。画面と物理の刻みが違うと、溜まるか足りなくなるため（Unity と Godot で最大 1.8 倍と 0.5 倍だった）。Core の `FieldPhysicsEvent::speed` がそのフレームの速度の変化（強さ × フレームの秒数。一瞬のものは強さそのまま）、`fieldPush`（C ABI `libera_field_push`）が剛体の重心の位置から向きと弱まりを決める。エンジンは範囲の剛体を探し、速度の変化として加えるだけ。Godot は `FieldPhysicsEvent::host` のエフェクトがいる World3D の剛体を押す。渦の回る向きは全エンジンで粒と同じ。
- Field Graph の **Collect External Shapes**（`WorldFieldCollectExternal`、Kind 4）。出力は符号つき距離、Inside、外向きの法線、表面の点、外へ押す力（内側で 1、外は Reach で 0）と、新しい出力 Velocity（セレクター 20）。CPU パッケージ（バージョン 1）が Field の行に書き込みの設定を持つ。
- Unreal: `ULiberaFieldSourceComponent`（TG_PostPhysics）、`ULiberaFieldReceiverComponent`（シミュレーション中のルートに加速度）。物理イベントは `OverlapMultiByObjectType` の範囲の剛体に AddImpulse / AddForce（速度変化 / 加速度）。§8 の 3 の案（`AddRadialImpulse` など）ではなく、押し方の 3 種類に合わせて自前で方向を決める。テスト `Tests/Engines/engine_fields.py`。
- Unity: `LiberaFxFieldSource` / `LiberaFxFieldReceiver`（`Rigidbody` に `ForceMode.Acceleration`）。物理イベントは `Physics.OverlapSphereNonAlloc` の剛体に `VelocityChange` / `Acceleration`。テスト `Tests/Engines/engine_fields.py`。
- Godot: `LiberaFieldSource` / `LiberaFieldReceiver` ノード（親の `RigidBody3D` を押す）。物理イベントは `intersect_shape` の `RigidBody3D` に `apply_central_impulse` / `apply_central_force`（質量を掛ける）。テスト `Tests/Engines/engine_fields.py`。
- 3 つとも同じフィクスチャ（`--world-field-fixtures` の `field-glue.txt`: Gust と Pebble）で同じ値（Receiver の Force y 1.5、Influence 0.5、物理イベント 1 件、Pebble の内側 -0.5 / 外 0.5、外した Hand は消える）。

**W7c Scene Depth（Unreal、2026-12-08）:**

- Field Graph の **Scene Depth** ノード（`WorldFieldSceneDepth`、Field name と Thickness）。CPU の Field 表には入らない（`WorldFieldTable.SceneDepths`）。CPU から読むとコンパイルエラー。
- GPU では、World Field ノードで Scene Depth の Field を読むと命令 55（`SceneDepth`、出力 Inside 1 / Distance 2 / Direction 4 = 法線 / Nearest 7 = 表面の点）に、**Collide** ノードは命令 56（`SceneCollide`、入力は位置・速度・(半径, 反発, 摩擦)、出力 position 0 / velocity 1 / hit 2）になる（`GpuWorldFieldBinding.BindSceneDepth`）。Float0 = Thickness。
- コンパイラは Field のスロットの後に `SceneDepth` のテクスチャスロット（`liberafx.sceneDepth`、配信では `builtin:sceneDepth`）を 1 つ足す。
- エンジンはそのスロットに線形のビュー深度（R32F、ホスト単位、何もない所は 0）を結び、マッピング 4 行に エフェクト→ビュー の 3 行（x 右、y 上、z 前）と (P00, P11, 深度の倍率, 1 / 幅) を入れる。倍率 0 は深度なし（当たらない）。遠近感のないカメラでは P00 と P11 を両方とも負にする（#627、[collide-shapes.md](collide-shapes.md)）。
- Unreal: `FLiberaGpuViewExtension::PostRenderBasePassDeferred_RenderThread` で SDK モジュール `SceneDepth`（Linearize）が深度を線形にし、次のシミュレーションのステップが読む（1 フレーム遅れ）。テストは `Libera.Runtime.SceneDepth`（`--scene-depth-fixtures`、平面の深度を注入）。
- 制限: 画面に映っているものだけ。

**W7c の Unity / Godot（2026-12-08）:**

- 命令 55 / 56 は共通の GPU インタープリター（`GpuParticle.lsl`）にあり、各エンジンはスロットにテクスチャとマッピング 4 行を渡すだけ。どちらも SceneDepth のスロットを受け付け、命令を照合する。
- Unity: `LiberaFxSceneDepth`。深度の出どころが無ければメインカメラに `Capture` し（読むエフェクトがいなくなれば止める）、カメラの描画後（`Camera.onPostRender` / `RenderPipelineManager.endCameraRendering`）に `_CameraDepthTexture` を SDK の Linearize で線形にする（`_ZBufferParams` と同じ式）。Unity のカメラは -z を向くので、ビューの z を反転する。Unity がカメラから描いたテクスチャは下の行から始まるので、ビューの y を 0 行目の側へ向ける（向きは Unity に聞く。#433）。URP はカメラの描画の終わりに `_CameraDepthTexture` を黒い絵に替えるので、`LiberaFxSceneDepthPass` がカメラのパスとして読む（自分で加わるので、レンダラーの機能も Depth Texture の設定もいらない）。テスト `LiberaSceneDepthVerification`（`Run` は注入、`RunCapture` はビルトインの実カメラ、`RunUrp` は URP の実カメラ。画面の 4 分の 1 に段がある）。
- Godot: `LiberaSceneDepthEffect`（CompositorEffect、透明パスの前）を現在のカメラの Compositor に自動で足す。ゲームが見せるカメラを変えたら付け替え、前のカメラからは外す（#647。Unity と同じく、読むものが誰もそのカメラを挙げなくなったとき）。描画用の射影（反転した [0, 1] の深度、Vulkan で y 反転）から d = -A + B / e として線形にし、P11 は絶対値を使う。テクスチャが変わったら uniform set を作り直す。Forward+ と Mobile で確認。テスト `scene_depth_smoke.gd`（注入と `-- --capture`）。
- 3 つとも同じフィクスチャ（`--scene-depth-fixtures`、`gpu-scene-depth.node.txt` に GPU ノードの id）で、16 粒が平面の上に止まり、Distance が高さと一致する。

## 9. Libera 中間シェーダー

### 9.1 問題

機能を足すたびに、各エンジンのシェーダーを手で書いている。

- Unreal（`.usf` / `.ush`）と Unity（`.compute` / `.hlsl`）でそれぞれ約 30 ファイル、合わせて約 9,000 行（2026-12-05 計測）。
- Godot は GLSL を C++ に埋め込んでいる（例: `src/Gpu/Shaders/*.glsl.inc`、`src/Fields/LiberaFluid2DShaderSource.h`）。

対応エンジンが増えるほど、この作業が増える。一方で、生成されるカーネルは C# の `Converter/Gpu/ShaderEmitter.cs` がすでに複数の形式（`ShaderFormat.Usf` / `UnityCompute` / `HlslInclude`）に出し分けている。

### 9.2 方針

- **書く言語:** HLSL に薄い互換層（Libera のマクロと型）を足したもの。リソースの宣言は、シェーダー本体ではなく**バインディング・マニフェスト**（スロット、型、用途）に書く。
- **変換の時期:** ビルド時、または書き出し時。実行時には変換しない。
- **変換器は差し替え可能:** エンジンごとの変換器を独立したモジュール（DLL）にする。新しいエンジンへの対応は、変換器を 1 つ足すだけで済む。
  - Unreal: `.usf` へ（ほぼ HLSL のまま、互換層を UE のマクロに置き換える）。
  - Unity: `.compute` へ（`#pragma kernel` とリソース宣言をマニフェストから生成する）。
  - Godot: DXC で SPIR-V へ。
- **拡張にも使う:** 組み込む側が足す Field の種類（§10）の GPU サンプリング関数も、中間シェーダーで 1 回書けば各エンジンで動く。

### 9.3 最初の検証

1 つのシェーダー（Field のサンプリング、または Fluid 2D の 1 パス）を中間シェーダーで書き、3 エンジン分に変換して、手書き版と結果が一致することを確かめる。

## 10. 拡張: 組み込む側が Field の種類を足す

```
MyField/
  MyField.json      ノード定義: 出力チャンネル、型、CPU/GPU 対応、パラメーター、必要な性質
  MyField.dll       CPU 用: C ABI の 2 関数（集める / サンプリングする）
  MyField.lhlsl     GPU 用: 中間シェーダーで書いたサンプリング関数
```

- 今のノード定義 JSON（`Editor/Assets/Nodes/*.json`）と同じ書き方にする。エディターは自動でノードとピンを出す。
- **適合テストキット:** 同じ点を CPU 版と GPU 版でサンプリングして一致するかを検査する。作った人が正しく拡張できたかを自分で確かめられる。
- トポロジーのソースや規則も、同じ形で足せるようにする（後の段階）。

## 11. GPU から CPU への読み戻し

1. **非同期のみ:** 同期の読み戻しは GPU を止めるので一切しない。非同期なら止まらず、2〜3 フレーム遅れる。Field はもともと 1 フレーム遅れの設計なので、遅れが少し増えるだけで仕組みに収まる。
2. **GPU 上で縮めてから読む:** 全パーティクルではなく、粗いグリッドの密度や個数、代表点に集計した小さなデータだけを読む。
3. **バッジ表示:** 収集ノードに「GPU 読み戻し」のバッジを付け、遅れのフレーム数と転送量の目安を表示する。重くなるのはエフェクトの作り方の結果だと、作る人に分かるようにする。

API: UE の RHI GPU Readback、Unity の AsyncGPUReadback、Godot の RenderingDevice の非同期取得。

## 12. カリング（コア内部）

作る人には見せず、Libera のコアが描画ごとに自動で行う。作る人に見えるのは、デバッグ用の統計表示（何個描いて何個捨てたか）だけ。

### 12.1 何が減るのか

| コスト | 画面外のパーティクルでかかるか | 細かいカリングで減るか |
|---|---|---|
| ピクセル（塗りつぶし・重ね塗り） | かからない（GPU は画面外の三角形を塗る前に捨てる） | 減らない |
| 頂点 | かかる | 減る |
| シミュレーション | かかる | 減らない |

VFX で一番重いのはたいていピクセルの重ね塗りなので、少数のスプライトを細かく捨てても得は小さい。細かいカリングが効くのは、メッシュのパーティクル、長いリボン、数十万〜数百万の GPU パーティクル、影を落とすパーティクル、CPU パーティクル（CPU で頂点を作って送るため）。

### 12.2 やり方

- **描画の回数は増やさない:** GPU の計算パスで領域（またはパーティクル）ごとに視界の中かを判定し、見えるものだけを詰めて、描画する個数を GPU 自身が書き込む（インダイレクト描画）。描画は 1 回のまま。CPU は何も読まない。
- **トポロジーの区切りを使う:** 描画に使うトポロジーは、シミュレーションを終えた後の位置で作られる。カリングに必要なタイミングと同じなので、リボンの帯、Chain の区間、Spatial の近所のまとまりを、そのまま捨てる単位にする。ID が安定しているので、前のフレームのまとまりを使い回せる。
- **トポロジーのない描画:** GPU で簡易に領域を分ける。
- **何もしない描画:** 得が小さいもの（少数のスプライトなど）。判断の材料はポリゴン数、パーティクル数、影の有無。
- **Field の空間索引は使い回さない:** Field の索引はフレーム開始時の位置で作られ、カメラの情報も持たないため。索引を作るコードは共有する。

### 12.3 優先度

| 方法 | 効果 |
|---|---|
| エフェクト単位のカリング + 見えないときのシミュレーションの間引き | 一番大きい（描画とシミュレーションの両方が減る） |
| 領域ごとの距離 LOD | 遠くの密集した領域を間引き、重ね塗りを減らす |
| 領域ごとの細かいカリング | 12.1 の場面で効く |
| 遮蔽カリング | 半透明は深度テストで塗る前に捨てられるので、主に頂点が減る |

実際の効果は Unreal で計測して確かめる（エンジンの起動は事前に確認する）。

## 13. M1–M3 との関係

| 既存 | 扱い |
|---|---|
| Field 契約（C# / ネイティブ）、`field::PolylineIndex`、2D 格子サンプル | そのまま土台にする |
| Fluid 2D ノード | Field Graph 専用のノードに移す |
| `CpuParticleRibbonField`（名前で別システムを指定） | 済: Collect Libera Particles の Shape = Ribbon と World Field の Along / Tangent に置き換えた（ノードと op 0x6E は削除） |
| field-core.md の M4（GPU Ribbon Field） | W6 に吸収する |

## 14. マイルストーン

- [ ] **S1 中間シェーダーの検証:** 互換層とバインディング・マニフェストを決める。1 つのシェーダーを Unreal / Unity / Godot（DXC → SPIR-V）へ変換し、手書き版と一致させる。変換器のモジュール境界を決める。
- [x] **W1 3 つのグラフの土台:** ファイル形式（Field / Topology / Effect）、新規作成の 3 枚のカードとタブ、グラフの種類ごとに置けるノード、性質の照合、検証・ペースト・MCP での制限。
- [x] **W2 世界の Field（CPU）:** ネイティブの Libera System の登録簿、タグと問い合わせ、公開と収集、自分の除外、フレーム開始時の状態、上限、ライフタイム。Field Graph のカテゴリノードと Add Node ▸ Field、近接セット。**気を集めるクリスタルサンプル（CPU パーティクル同士）。**
- [x] **W3 ルートのトポロジーと描画の統合（Unreal。Unity / Godot は W8）:** ソースノード（パーティクルシステム、手で置いた点、位置の履歴）、規則の共通化、Ribbon（旧 Flexible Plane）とパーティクルのリボンを 1 つの「トポロジーを描くもの」に移す。
- [x] **W4 Field の記憶と Field のトポロジー（Unreal。Unity / Godot は W8）:** 入った時刻と順、Field が集めたものをソースにする。**FieldTethers サンプル（CPU）。**
- [ ] **W5 共有の過去点バッファとルートの Trail:** 点ごとの時間情報と Presence、既定の見た目。今のパーティクルの Trail を寄せる。
- [ ] **W6 GPU:** 世界の GPU Field、GPU のトポロジー、条件付き読み戻し（GPU 上での集計、バッジ）。field-core.md の M4 を含む。
- [ ] **W7 物理とエンジン（Unreal 先行）:** W7a Field Source コンポーネント、W7b 問い合わせ・Receiver・物理イベント、W7c 深度バッファ（§8 の表）。Field への書き込み（時間の形、共有グリッド、送り先）。**プラズマボールと爆発のサンプル。** 2026-12-08: 3 エンジンで完了（§4.6、§8）。サンプルは `FieldExplosion` / `FieldPlasmaBall`。
- [ ] **W8 Unity / Godot:** 中間シェーダーの変換器と、グルー（Libera System の保持、外部形状、問い合わせ、物理イベント）。W4 / W6 までの Field とトポロジー（W8-1〜W8-5、命令 52 / 53）は 2026-12-07 に完了。W7 のグルーと Scene Depth は 2026-12-08 に完了。W5 の分は、Unreal に入ってから足す。
- [ ] **W9 後回し:** W7d コリジョン形状の自動収集、W7e UE の Global Distance Field。

カリング（W と並行して進められる）:

- [ ] **C1:** エフェクト単位のカリングと、見えないときのシミュレーションの間引き。
- [ ] **C2:** GPU での細かいカリング（パーティクル単位、トポロジーの区切り単位）とインダイレクト描画。まずメッシュのパーティクル、リボン、影。
- [ ] **C3:** 領域ごとの距離 LOD と遮蔽カリング。

LOD は 2 つに分かれる。コアが自動で行う部分（C1 の見えないときの間引き、C3 の領域ごとの距離による間引き）と、作る人が決める部分（品質の段階、距離ごとの発生量、遠くでは止めるシステム、簡易なマテリアル）。後者は別の設計メモで扱う。品質の段階は、エンジンから渡される `HostQualityTier`（Low〜Cinematic）とその比較がすでにある。距離による LOD は今のコードにまだない（2026-12-06 確認）。

## 14.1 W6 の設計（GPU、2026-12-06 決定）

順番は W6-1 → W6-2 → W6-3。新しく書く GPU のシェーダーはシェーダー SDK（shader-sdk.md）のポータブルなソースで書き、Unreal 用を生成する。Unity / Godot は W8 で生成するだけにする。

**W6-1 GPU パーティクルが世界の Field を読む（field-core.md の M4 を含む）**

- 集めるのは今と同じ CPU 側。フレームの最初に `world_field::Frame` が全エフェクトのソース（CPU パーティクル、Attractor）を集め、読む側ごとにバインドする。GPU パーティクルを持つエフェクトも読む側になる。
- Field 表はエフェクトごとに 1 つ（CPU パッケージの中）。GPU パーティクルだけのエフェクトでも Field 表が届くように、システム 0 個の CPU パッケージを出す。
- バインドの結果（点と一様グリッド、リボンの折れ線、Attractor、記憶）を GPU 向けの平らな配列に詰める（`world_field::pack`）。ホストは `SpawnableHost::worldFieldGpuData` で、フレームごとに読む側の配列を返す。位置はすべてワールド空間で、エフェクトとワールドの行列も入れる。
- Unreal はホストの advance の後に配列を `ByteAddressBuffer` で上げ、GPU パーティクルのインタープリターに渡す。
- インタープリターの新しい命令 54 World Field（aux = Field 表の番号、integer = 出力の種類）。出力は CPU の World Field と同じ（Influence、Inside、Distance、Count、Direction、Nearest Point、Force、Along、Tangent、Captured …）。粒子の位置はシミュレーション空間なので、エンジンがシミュレーション空間 → ワールドの行列を渡す。
- サンプリングは SDK のモジュール `WorldField`（`WorldField.lsl`）に 1 回だけ書き、インタープリターがそれを含める。CPU の `world_field::sample` と同じ計算にし、同じ点で CPU と GPU の値が一致することをテストで確かめる（§10 の適合テストの最初の例）。
- 作る側: GPU パーティクルの DSL `worldField("Pull", position)` と GPU のノード World Field。Field 名は Field 表の番号に下ろす。
- 上限: Field ごとのソース数（`maxSources`）はそのまま。リボンの近接は GPU でもグリッドで探し、1 回の問い合わせで見るセグメント数に上限を設ける。

**W6-1 の進み具合（2026-12-06、Unreal で完了）**

- ネイティブ: `world_field::pack`（配列の並びは `LbWorldField.h` に書いた）、`PolylineIndex::exportGrid`、CPU パッケージ（Field ごとのフラグ。bit 0 = GPU パーティクルが読む）。フラグの立った Field を持つ CPU の世界は、バインドのたびに詰める。`SpawnableHost::worldFieldGpuData` と C ABI `libera_spawnable_host_world_field_gpu_data`（W8 の Unity / Godot 用）。システム 0 個の CPU パッケージでも集めて詰める。
- C#: GPU の命令 `WorldField`（54）、DSL `worldField("Field:output", position)`（出力を省くと Influence）、`GpuProgram.WorldFields`（エフェクトの Field 表。コンパイル時に `GpuWorldFieldBinding` が入れ、読む Field に GPU フラグを立てる）。Field 表に無い名前はエラー。World Field を読む GPU プログラムは Unreal / Unity / Godot で動く（Unity / Godot は W8 で対応）。GPU ワークスペースでノードを追加し、インスペクターで Field と出力を選べる。
- シェーダー: SDK のモジュール `Core/Shared/Shaders/WorldField/`（`material` プロファイルの関数ライブラリ）から `LiberaWorldField.ush` を生成し、インタープリターが含める。データは読むだけの SRV（`buffer`）で渡し、語数は定数で渡す（`GetDimensions` は使わない）。インタープリターの SRV は 64 本中 8 本（docs/design/limits-and-costs.md）。
- 粒子の位置はエフェクト空間として読む（Draw Matrix をつながない GPU パーティクルはエフェクト空間でシミュレーションする）。Draw Matrix をつないだ GPU パーティクルの空間の変換は、W6-2 で決める。
- 確認: Unreal の実 RHI で `Libera.Runtime.WorldField` に GPU パーティクルを足し、原点の GPU 粒子と CPU 粒子が同じ Ki の値（Influence 0.111、Inside 1、Distance 4、Count 1、Nearest x 4）になることを確かめた。`Libera.GPU` の失敗 7 件は変更前の HEAD でも同じだった。
- ついでに直したもの: ルートで GPU ワークスペースを編集すると Field / Topology のレイヤーが落ちていた（インライン編集の経路に `KeepLayers` が無かった）。

**W6-2 GPU パーティクルをトポロジーのソースにする**

- Topology の Source に GPU パーティクルシステムの Source 名を入れられるようにし、Ribbon Draw が描く。Trail / Chain / Radial の規則を GPU の計算パスで作り（SDK のモジュール）、頂点と添字を GPU 上に書いて、インダイレクト描画で 1 回で描く。CPU は読まない。
- 今の実験的な GPU リボン（`LiberaGpuTrailRibbon` / `OrderedRibbon` / `TopologyGraph` などの手書き usf、GPU リボンの下書きと書き出し、プロパティの GPU リボン欄）は、置き換えたあとで消す。

**W6-3 GPU パーティクルを Field に集める（条件付きの読み戻し、§11）**

- Collect Libera Particles が GPU パーティクルのシステムも集める。GPU 上で粗いグリッドの個数・代表点に縮めてから、非同期で読み戻す（2〜3 フレーム遅れ）。
- エディターでは、収集ノードに「GPU 読み戻し」のバッジ（遅れのフレーム数と転送量の目安）を出す。

**W6-2 の進み具合（2026-12-07、Unreal で完了）**

- 作る側: GPU Particle ノードに Source name。Topology の Trail / Chain / Radial のソースに入れると、`TopologyLayer.Lower` が Ribbon Draw に GPU の経路（`ParticleRoute.Gpu`）を付ける。その Ribbon Draw は描画設定から外れ、GPU プログラムの配信に `topologyDraws` として載る（1 プログラム 8 個まで）。Trail の点数 × 容量は 2M まで。GPU の経路は固定のシェーダーで描くので、エンジンのマテリアル、プロシージャルのマテリアル / テクスチャ、Width / Tint の配線はエラーにする。Ribbon Draw に Additive（GPU パーティクル用）を足した。
- シェーダー: SDK のモジュール `GpuTopology`（Trail が粒子のスロットごとの履歴を更新、Build が点と区間を不可分な加算で詰める、Args が描画の引数を書く）と `GpuTopologyDraw`（Catmull-Rom で分割し、カメラ向きまたは十字の帯を 1 回のインダイレクト描画で描く）。
- CPU との違い: Chain は GPU のエミッターがリング状に埋めるスロットの順をたどる（64 スロット以内の次の生きた粒子が若ければつなぐ）。再利用されたスロットは新しい Trail を始める。尾の細り方は制御点で計算する。
- Unreal: `LiberaGpuTopology.h/.cpp`。シミュレーションの各ステップの後に Trail / Build / Args を記録し、Counters の 4..7 を間接描画の引数バッファへコピーする。ビルボードの後に同じポストプロセスのパスで描く（深度は見ない、ビルボードと同じ）。幅はスプライトと同じ換算（Size × Width × SizeScale × 2 × UnitsPerMetre）。CPU は何も読まない。
- テスト: `--topology`（Lower、配信、上限、配線のエラー）、`--shader-sdk`（全カーネルを DXC で）。`Tests/Engines/gpu_topology.py`（実 RHI で Trail / Chain / Radial の点と区間と描画の引数を読み戻して確かめる。テストだけが読む）が実 RHI で通った。
- 古い実験的な GPU リボン（手書きの usf、プライベートな LFGD / クックの配信とアセット、承認と authority、プレビューと素材のレーン、共有 Topology、TopologyGraph / TopologyPrepare とその試作、Unity / Godot の版、エディターと MCP の GPU リボン操作、仕様書）は消した（2026-12-07）。GPU の実行マニフェストはバージョン 4 だけで、`ribbonPrograms` は断る。GPU Particle の Emitter Position は断り、Emitter Matrix をつなぐよう案内する。Unity / Godot はビルドしていない（W8 で確かめる）。

**W6-3 の進み具合（2026-12-07、Unreal で完了）**

- タグ（エフェクトのタグ ∪ ノードのタグ）を持つ GPU パーティクルのシステムが Field のソースになる。コンパイル時に `GpuFieldReadback.Bind` がタグを記録し、配信に `fieldSource`（タグ、セルの大きさ = GPU Particle の Field readback cell、スロット 1024）を載せる。タグが無ければ何も起きない（コストはゼロ）。
- ネイティブ: `SpawnableHost::setGpuFieldSource`（エフェクト空間の代表点と id）と `gpuFieldSourceCollected`。`world_field::Frame` のソースに `collected` の印を足し、Collect Libera Particles がそのソースを取ったときに立てる。
- シェーダー: SDK のモジュール `GpuFieldReduce`。生きた粒子ごとに粗いセル（±512 セル）を求め、ハッシュ表の枠を compare-exchange で取り、個数とセル内の位置の合計を足す。CPU は占められた枠ごとに、粒子の平均の位置に代表点を 1 つ置く。
- Unreal（2027-01-01 からは Core の `LbGpuSource.h` が決めて解き、Unreal は写すだけ）: どこかの Field がタグを集めている間だけ、各ステップで表を作り、3 つの `FRHIGPUBufferReadback` のリングに非同期でコピーする。後のステップで終わったものを読み、ゲームスレッドがホストに渡す（2〜3 フレーム遅れ）。全部が使用中ならそのステップは飛ばし、待たない。集める Field が無くなったら点を消す。インスタンスが消えたらソースも消す。
- エディター: Collect Libera Particles に「GPU 読み戻し · 2〜3 フレーム遅れ · 約 20 KB/フレーム」を表示する（このエフェクトの GPU システムを集める場合はその数も）。
- 位置はシミュレーション空間をエフェクト空間として読む（W6-1 と同じ。Draw Matrix をつないだ GPU パーティクルは未対応）。代表点 1 つはセル 1 つなので、Count はセルの数になる。
- テスト: `--world-fields`（配信、タグ、ゼロコスト、セルの範囲、バッジの数）、ネイティブの `liberafx_world_field_memory_tests`（`collected` の印）。Unreal の `Libera.Runtime.GpuFieldReadback`（GPU だけのエフェクトの粒子を CPU の Crystal が数フレーム遅れで 1 点、約 2 の距離に数える）が実 RHI で通った。

## 15. 未決事項

- ~~同じタグの Field が複数あるときの既定の合成方法~~ → 加算（Combine で最大 / 最小も選べる。2026-12-08）。
- 上限の既定値（ソース数、セグメント数、過去点の長さ）。
- Libera System とエンジンのワールドの対応（UE の `UWorld` ごとに 1 つ、エディターのプレビューは独立）。
- Field Graph のプレビューに置く代役ソースの保存先（ファイルに保存するか、エディターの設定にするか）。
- 共有グリッド（残る風）: 1 m の疎なセルをワールド全体で持ち、読む側には各軸 64 セルまでのブロックを渡すことにした（2026-12-08）。セルの大きさを変えられるようにするかは未定。
- C2 を自動で有効にする判断の閾値。
- LOD の作る人向けの設定（品質の段階とエンジンの品質設定の対応、距離ごとの発生量、システムの停止）。別の設計メモにする。
- 中間シェーダーの互換層の範囲（テクスチャのサンプラー、アトミック、Wave 命令をどこまで抽象化するか）。

## 16. 進捗メモ

- W1（2026-12-06）:
  - タグ: `Editor/Models/Graph/LiberaTags.cs`（書式検査、行番号つき診断、マージ、親の補完、転送、Any/All/None）、`Editor/Assets/Tags/Core.tags.json`、`Editor/Services/Assets/TagCatalog.cs`（アクティブなプロジェクトのグループライブラリのフォルダーにある `Project.tags.json` を、起動時・プロジェクト切り替え時・ファイル変更時にマージ）。
  - 3 つのグラフ: `Editor/Models/Graph/GraphLayers.cs`。Field / Topology グラフは、ルートにある非表示のコンテナノード（`FieldLayer` / `TopologyLayer`）の子グラフとして持つ。既存のパス処理、Undo、保存、コピー、MCP がそのまま使える。Effect のキャンバスには出さず、コンパイル時に外す。ノード定義の `places`（#121、[node-availability.md](node-availability.md)。旧 `layers` を置き換え）で置けるグラフを決め、検証と Add Node で照合する。プロジェクト形式 30。
  - タグの保存: ノードのパラメーター `liberafxTags`（型 `liberaTags`）。エフェクトのタグは Field コンテナに付ける。
  - 画面: グラフ上部の Field / Topology / Effect タブ、新規作成時の 3 枚のカード（矢印なし）、タグのチェックボックスの木（検索、タグを追加、一覧にないタグを赤で表示）。
  - テスト: `--tags`、`--graph-layers`。`--emission-graphs` は変更前から失敗している（Undo の比較）。
- W2（2026-12-06）:
  - ネイティブ: `Core/Source/Fields/LbWorldField.h/.cpp`。EffectWorld の各フレームの最初に、全インスタンスのタグ付き CPU パーティクル（ワールド座標）と公開された Attractor を集めたスナップショットを作り、各 CPU パーティクルワールドに束ねる（定義ごとに一様グリッド）。実行順やワーカーに結果が左右されない。フレームの終わりに外す。
  - ホスト: `SpawnableHost::setWorldMatrix`（C ABI `libera_spawnable_host_set_world_matrix`、既定は単位行列）。ルートとテンプレートインスタンスの CPU ワールドの両方が対象。単独で advance したホストは自分だけのワールドになる（Exclude this effect をオフにした Field だけが値を持つ。プレビューもこれで動く）。**2026-12-08（#92）で廃止**: `setWorldMatrix` は無くなり、Field の読み書きはシステムごとの Draw Matrix（CPU パッケージ v9 の draw 行、GPU は `setGpuFieldSourceDrawMatrix`）で座標を変換する。オーナーの位置は暗黙には入らず、Owner Matrix を Emitter / Draw Matrix につないだときだけ追従する。
  - CPU パッケージ: システムごとのタグ（エフェクトのタグ ∪ ノードのタグ）と Field 表。今はどちらも常に入る（Field もタグも無ければ 0 個）。
  - Field グラフのノード: Collect Libera Particles / Publish Attractor / Collect Libera Fields（`layers: ["field"]`）。Effect グラフの CPU ノード World Field（名前で Field を参照）は、非表示の読み取り（op 0x70 スカラー、0x72 Vector3、0x75 色。複数の出力・位置・Enabled は 0x7A、[field-kinds.md](field-kinds.md) §11）に下ろす。
  - テスト: `--world-fields`（気を集めるクリスタル: クリスタルが Ki の粒子を集め、オーラがクリスタルに引かれる）。
  - Add Node ▸ Field ▸ ◇名前: Field グラフにある名前ごとに項目を出し、置くと World Field の Field 名が入った状態になる（CPU ステージの中でだけ置ける）。
  - 近接セット: Collect Libera Particles に Shape（0 点、1 リボン = 各システムの連続する ID をつなぐ）。World Field に Along / Tangent（詳細表示）。Ribbon Field ノードはこれに置き換えて削除。サンプル CpuRibbonGlow（#368 で一覧から外し、テスト用のグラフ RouteFixtures.RibbonGlow にした）はタグ Libera.Trail（Core に追加）とリボン形の Field を使う。テスト: `--cpu-particles`。
  - Unreal: アクターのルートのトランスフォームを毎フレーム渡す。分離した UE 5.7 プロジェクトで `Libera.Runtime.WorldField`（`--world-field-fixtures` で作るクリスタル / オーラ）が .NET と同じ値で通った。ついでに Render Graph のスプライトの CustomPrimitiveData 未設定（Play で assert）を修正。
  - 残り: エディターのプレビューで複数エフェクト（他のエフェクトを代役として置く）、Unity / Godot のワールド行列。
- W3-1（2026-12-06、エディターとコンパイラーのみ。エンジンに渡す形は変えない）:
  - ノード: Topology グラフの Source（`source` = Source 名）と Topology Output（`name` = ◆名前、入力 `points`）。Ribbon Point List / Point History に `sourceName`、Ribbon Draw に `topology`。Ribbon Draw の `points` 入力は非表示（`inputPorts[].hidden`。つながっているときだけ出る）。
  - `Editor/Models/Graph/TopologyLayer.cs`: `Lower` はコンパイルの前（`StripLayers` の直前）に、◆名前 → Topology Output → Source → 同じグラフにある Source 名の producer を解決し、producer → Ribbon Draw の内部の配線に戻して `topology` を外す。前と同じパッケージになり、二度かけても変わらない。名前の重複、Source の未接続、見つからない名前はエラー。
  - 移行（プロジェクト形式 31）: 前の版で配線した producer → Ribbon Draw は、開くときに Source 名（ノード名から）、Topology グラフの Source → Topology Output、Ribbon Draw の ◆名前に置き換える。ID は名前から決まるので、履歴の状態とも一致する。グループアセットの中身は配線のまま（そのままコンパイルできる）。
  - Add Node ▸ Topology ▸ ◆名前（Field の ◇名前と共通の `NamedNodePreset`）。
  - テスト: `--topology`。
- W3-2（2026-12-06、ネイティブで一本化。Unreal 先行）:
  - 方針: パーティクルのリボンも Ribbon Draw が描く。点を帯にするのは Point List / History と同じ `libera_ribbon_generate_ribbon`。前からある CPU リボンの仕組み（`LbCpuRibbonOwner` / `Playback` / `CpuConsumer` など）は、移し終えたら外す。
  - ネイティブ: `Core/Source/Renderer/Ribbon/LbRibbonTopology.cpp`（C ABI は `Renderer.h` の `libera_ribbon_topology_*`）。毎フレーム、システムの生きているパーティクル（`LiberaCpuParticleSnapshot`）を受け取り、Chain（生まれた順、`maxSegment` より離れたら切る）か Trail（パーティクルごとの過去の位置。死んだら尾が縮んで消える）で帯の列を作る。幅は粒の size.x、色は粒の色に、Ribbon Draw の Width / Tint を掛ける。テスト: `liberafx_ribbon_topology_tests`。
  - 共通のアダプター（`LbRibbonAdapter.h`）に particles モードと、パーティクルを読む関数を足した。Unreal はアダプターに、描画と同じ範囲（ルート / 子インスタンス）の `ReadCpuParticleBatch` を渡すだけ。HDR の粒の色は頂点色のために 0..1 に丸める。
  - エディター: Topology グラフに Trail（点の数、長さ秒）と Chain（これより離れたら切る）。CPU パーティクルシステムに Source 名。`TopologyLayer.Lower` は、ソースがパーティクルなら配線せず、Ribbon Draw の非表示パラメーター `particleTopology` にシステムと規則を入れる。レンダー設定の ribbon は `sourceKind: "particles"`、`sourceNodeId` = システムの ID（CPU パッケージのシステム ID と同じ）、`topology { rule, trailPoints, maxAge, maxSegment, maxParticles }`。パーティクルに規則が無い、Point List / History に規則がある、容量が 65536 を超える、はエラー。
  - テスト: `--topology`、`Tests/Engines/topology_ribbon.py`（`--topology-fixtures` の噴水だけ / Trail / Chain を実 RHI で再生し、リボンの分だけ送る量が増えることを確かめた）。
  - 見た目（4833acb）: Trail / Chain に Tail Width / Tail Alpha（頭が 1、尾がこの値。Trail の既定は 0 で細く薄く消える）、Min Distance（Trail の点の間隔。頭は動き続け、離れたら点を確定）、Smoothing（Catmull-Rom の分割数 1..16）。レンダー設定の `topology` に `tailWidth`、`tailAlpha`、`minDistance`、`subdivisions`。
  - 下書きの移行（155fc29）: 開くときに CPU パーティクルの Trail / Chain の下書きを、Source 名 → Topology グラフの規則 → Topology Output と、システムの横の Ribbon Draw（◆名前）に置き換える。幅、Cross、UV のタイル、Trail の点の数と間隔、幅カーブの尾の比、分割数を引き継ぐ。それ以外の下書きは捨てる。テスト: `--topology` の `VerifyDraftMigration`。
  - 前の仕組みの削除: エディター（058af36。CPU リボンの書き出し、MCP のツール 14 個と書き出し 6 個、プロパティの CPU 欄）、ネイティブ（`LbCpuRibbon*`、`LbCpuTrailHistory`、`LbCpuTopologyAttributes`、LFXP v7 / v8 / v9 の ribbon と LFXP16 のスプライトのトポロジーの読み込み、ホストの CPU リボン実行モード）、Unreal（`LbUnrealCpuRibbon*`、`LiberaCpuRibbonSceneRenderer`、`LiberaPrivateCpuRibbonScene`、エディターの CPU リボンの取り込み / 承認 / 詳細、スプライトのトポロジーのイベントバッチ）、Godot / Unity の CPU リボンのオフスクリーン診断。CPU のトポロジーのジャーナル（claim / validate / inspect / capture / commit / abort）と `ParticleTopology` のモデル（移行と GPU の下書きで使う）は残す。
  - 残り: Unity / Godot で particles の ribbon を描く（今はコンパイルだけ通る）、GPU パーティクルのリボン（W6 の GPU のトポロジー。今の GPU リボンの下書きと実験的な書き出しはそれまで残す）。
- W4（2026-12-06、CPU。Unreal 先行）:
  - Field の記憶（§4.5）: Collect Libera Particles に「入ったものを覚える」（`memory`）、中心（`offset`）、「忘れるまで」（`forget` 秒）。中心から Radius 以内に入ったパーティクルを「インスタンス + システム + パーティクル ID」ごとに覚え、入った時刻と順を持つ。外に出て（または死んで）`forget` 秒たつと忘れる。時間が戻ると全部忘れる。記憶は読む側の CPU パーティクルワールドが持ち（`world_field::Memory`）、毎フレームのバインドでエフェクトの時刻（`rootAge`）を使って更新する。CPU パッケージ（Field の行に memory と forget）。
  - World Field に Captured / Time Since Captured / Capture Order（詳細表示。Points 形のとき、最も近い粒子について）。op 0x70 のセレクター 17〜19。
  - Field のトポロジー（§6.4）: Topology グラフの Source に覚える Field の名前を入れると、Field が今つかまえているものが点になる（id = 入った順で、覚えている間は変わらない。位置はエフェクトの空間）。規則は Trail / Chain / 新しい Radial（中心から 1 点ずつへの線。Field では中心 = Field の中心 + Radial の Center）。`SpawnableHost::cpuFieldRead`（C ABI `libera_spawnable_host_cpu_field_read`）、ネイティブのトポロジーの規則 2（`LIBERA_RIBBON_TOPOLOGY_RADIAL`、`LiberaRibbonTopologyDesc` に center）。Ribbon Draw の render config は `sourceKind: "field"` と `field`（Field 表の番号）。Unreal は描画の範囲ごとに Core の `LbRibbonHostUpdate.h` で読む。Field のトポロジーは、Ribbon Draw の横に CPU パーティクルシステムが要る（Field 表を持つのが CPU パーティクルワールドのため）。
  - サンプル FieldTethers: 半径 5 の球に出る破片（Libera.Debris）を Core（Publish Attractor）が引き寄せ、Swallowed（覚える Collect、半径 2.5）が入った順に覚え、Swallowed → Radial → Tethers で中心から捕まえたものすべてへ接続線を引く。捕まった破片は Captured で明るくなる。Exclude this effect をオフにしているので、プレビュー単独でも動く。
  - テスト: ネイティブ `liberafx_world_field_memory_tests`（入る・出る・戻る・忘れる・時間の巻き戻し・上限・自分の除外）と `liberafx_ribbon_topology_tests` の radial、`--world-fields`（FieldTethers: CPU パッケージ、render config、捕まえたものが半径内で入った順に並ぶ、エラー）、Unreal `Libera.Runtime.FieldTethers`（実 RHI。120 フレームで Swallowed が 58 個を保持し、接続線の分だけ送る量が増える）。
  - 残り: Field 自身の年齢と強さのカーブ（§4.5 の 1 つ目）、Ribbon 形の Field での Captured、他のエフェクトから記憶を読むこと（今は持ち主のエフェクトだけが読める）、Unity / Godot での描画（W8）。
- W8（2026-12-07〜、Unity / Godot）:
  - 範囲: W8-1 CPU の世界の Field、W8-2 CPU のトポロジー（Ribbon Draw のパーティクル / Field ソース）、W8-3 GPU パーティクルが世界の Field を読む、W8-4 GPU のトポロジー、W8-5 GPU パーティクルを Field に集める。GPU パーティクルが Field テクスチャを読む命令（52 / 53、Sample Field / Field Inside）も Unity / Godot にないので足す。W5 と W7 は Unreal でもまだ無い。Fluid 3D は Unreal だけ（W8 の範囲外）。
  - W8-1 / W8-3（完了）: Unity（`transform.localToWorldMatrix`）と Godot（いちばん近い Node3D の祖先）が、advance の前にエフェクトのワールド行列を `setWorldMatrix` で渡す（Unreal はアクターのルート）。（#92 以降は、同じ行列を Owner Matrix として毎フレーム渡す。上の W2 の注を参照。）GPU は命令 54 を受け付け、ホストの `worldFieldGpuData` を毎フレーム `WorldFieldData` に上げ、語数を `WorldFieldWordCount` に入れる（Godot は足りないとバッファを大きくして uniform set を作り直す）。C ABI の `libera_spawnable_host_cpu_field_read` と `libera_spawnable_host_world_field_gpu_data` はコンテナとインスタンスを受け取る（子スコープ用）。`--world-field-fixtures` は Unity が GPU ノードをバインドするための `world-field-gpu.txt` も書く。
  - 確認: Godot の `world_field_smoke.gd`、Unity の `LiberaWorldFieldVerification`（Play Mode）とも、Unreal の `Libera.Runtime.WorldField` と同じ値（Crystal の Ki = 0.111 / 1 / 4 / 1、Aura の引き寄せ -1.2 / 0.6 と -1 / 0.5、GPU の Ki が CPU と一致、最近点 x = 4）。.NET の `--world-fields`。
  - W8-2（完了）: Unity と Godot が Ribbon Draw のパーティクル / Field ソースを共有の `ribbon_adapter` と C ABI `libera_ribbon_topology_*` で組み、描く（古い CPU リボンの経路は使わない）。確認: `Tests/Engines/topology_ribbon.py`。
  - W8-4（完了）: GPU のトポロジー（Trail / Chain / Radial）。生成カーネル GpuTopologyTrail / Build / Args をシミュレーションの後に回す。Unity は `LiberaGpuTopology`。Godot は SDK のコンピュート `gpu-topology-publish` で点・線分・カウンタを RGBA32F 画像（Texture2DRD）に写し、SDK のマテリアルライブラリ `gpu-topology-strip` を使う空間シェーダーが 1024 枚ずつの四角形のまとまりで描く。Godot の push constant は反映された大きさと完全に一致させる（12 バイトの所に 16 バイトを渡すと失敗する）。確認: `Tests/Engines/gpu_topology.py`（どれも Trail 2286 点 / 2116 線分などで一致）。
  - W8-5（完了）: GPU パーティクルを World Field に集める。GpuFieldReduce で粗いセルのハッシュ表（4 語の見出し + 1024 スロット × 5 語）に縮め、非同期で読み戻す（Unity `AsyncGPUReadback`、Godot `buffer_get_data_async`）。3 本まで並べ、空きが無いステップは待たずに飛ばす。メインスレッドで C ABI `libera_spawnable_host_set_gpu_field_source` に渡し、集められたかは `libera_spawnable_host_gpu_field_source_collected` で知る（Unreal と同じ受け渡し規則）。確認: Godot `gpu_field_readback_smoke.gd`、Unity `LiberaGpuFieldReadbackVerification`、Unreal `Libera.Runtime.GpuFieldReadback`。
  - 命令 52 / 53（完了）: Unity と Godot も Field2D スロットを受け付ける。契約（semantic / valueType / unit / backend / sampling / outOfBounds / time と provider の outputId）から Unreal の ReadFieldSlot と同じ符号（チャンネル | 範囲外 << 4 | Nearest << 8）を作り、命令と照らし合わせる。スロットには提供元の `FieldOutput` を貸し、毎フレーム FieldMappings の行（行 0 / 1 = 提供元の UV、行 2 / 3 = 提供元の軸と格子の幅 / 高さ）を計算して上げる。Fluid 3D の体積は Unreal だけ。確認: Godot `fluid_2d_field_consumers_smoke.gd`、Unity `LiberaFluid2DFieldConsumersVerification`、Unreal `Libera.GPU.Fluid2D.GeneratedFieldConsumers`。テスト用の `generated-fields` / `generated-mask` は提供元の平面を 100 単位にした（Unreal のテストと同じ）。
- W7（2026-12-08、Unreal → Unity / Godot）:
  - 書き込み（§4.6）: Publish Field の形・押し方・時間の形・物理・残る風、Collect Libera Fields の Combine。コア `LbWorldField.cpp` / `LbWorldFieldLinger.cpp`、CPU パッケージ、GPU の Field の記録は 24 語（Attractor）/ 20 語（外部形状）、見出しの 18 語目 = combine、19 語目 = strength、20 語目 = 残る風のブロック。
  - グルー（§8 の W7a / W7b）と Scene Depth（W7c）を 3 エンジンで。詳しくは §8。
  - テスト: ネイティブ `liberafx_world_field_write_tests`（形、押し方、時間、合成、外部形状、物理イベント、残る風）、`--world-fields`（`WorldFieldTests.Writes.cs`）、`Tests/Engines/engine_fields.py` / `scene_depth.py`、カメラの深度は `LiberaSceneDepthVerification` と `scene_depth_smoke.gd`。
  - D3D11（Unity）の教訓: `[loop]` の中でベクトルの成分に動的な添字で書くと「can't unroll loops marked with loop attribute」になる。select の式で書く。
  - 流体への風（§4.6）: Fluid 2D のピン Pushed by。`Fluid2D.lsl` が `WorldField.lsl` を読み込み、セルの中心（範囲の中心からのメートル）を `Placement[0..2]` でエフェクト空間へ移して読み、`[3..4]` で範囲の軸へ戻して ApplyForces / ShallowWater に足す。Field の番号 + 1 は `ForceNodes[0].z`。ネイティブの uniform は 608 バイト（`setFluid2DDomainToEffect`）。エディターは `pushedBy`・`stepOrder`・`inLoop` を流体の項目に出す。各エンジンは毎フレームその範囲の World Field の語と「範囲 → 面 → ワールド → エフェクト」の行列を渡す。確認: `Tests/Engines/fluid_wind.py`（FluidSmoke と FluidWind。1/60 秒 × 120 ステップで 3 エンジンが一致：濃さ 1287.155 / 325.966、重心 0.2385）。Unity のバッチモードは `Time.captureDeltaTime` で刻みを固定する（固定しないと 2 秒で 7000 フレーム以上回り、結果が変わる）。
  - UI: Field ノードの設定を選択肢（enum `WorldFieldShape` / `Push` / `Time` / `Combine` / `Match` / `ParticleShape`）にし、効かない設定は灰色（`enabledWhen` に `notEquals` を追加）。`--field-ui-review` が実際の Inspector を英日で描いて確かめる。
  - サンプル（`Editor/Assets/Samples`）: FieldExplosion（Blast: 点、強さ -50、一瞬 0.15 秒、物理、Linger 1.5。砂ぼこりは Air で Libera.Wind を読む）、FieldPlasmaBall（Sparks を半径 1 の球面に保ち、火花の Topology Graph の Radial で放電の線（#368 から。前は Arcs が覚えて World Topology で引き、線が 1 フレーム遅れた。覚える Field から線を引く見本は AkiraField）。Hand は Collect External Shapes で強さ -40、届く距離 3）。タグ Libera.Hand / Libera.Spark を Core に追加。テスト `--world-fields` の `FieldSamples`（Linger ありは爆発の後も広がり続ける、剛体への衝撃 1 回、手があると火花の平均 x が 0.14 → 0.52）。
  - 残り: 残る風の Fluid 2D への書き込みと移流、Unity の URP での実カメラ深度の確認、サンプルのエンジン上での見た目の確認。
