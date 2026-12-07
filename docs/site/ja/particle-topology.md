---
title: パーティクル Topology ・リボン
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [帯・軌跡を作る](ribbon-draw.md)

# パーティクル Topology ・リボン

**パーティクル Topology** は、パーティクル同士のつながり方や軌跡の作り方を定義する仕組みです。パーティクルを単なる独立した板（スプライト）として描くだけでなく、`CPU Particle`（または `GPU Particle`）内部の **Local Topology** で接続グラフを組み、任意の Topology ノードを **Ribbon** や **Sprite** レンダラーへ割り当てられます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## Local Topology での編集手順

1. **CPU Particle Flow** 画面で **Topology** カードの **Local Topology を編集** をクリックします（または **+ Renderer を追加** から **Ribbon** を追加します）。
2. DAG 画面で Topology ノード（`Chain`、`Trail`、`Spatial`、`ShortestPath`、`NeighborPropagation`、`Filter`、`Merge`）を追加し、下の出力ピン（`●`）から上の入力ピン（`○`）へドラッグして接続します。
3. Flow 画面で **Ribbon** レンダラーカードを選択し、インスペクターから使用する Topology ノードを指定します。
4. Flow 画面の何もない背景をクリックするとコンテナ全体のプロパティが表示され、Topology カードや Renderer カードをクリックするとそのカード専用の設定だけが表示されます。

---

## 各 Topology タイプの詳細と使い分け

### Chain（`Chain`）
**現在生存している複数のパーティクル同士** を、生存順（`0 → 1 → 2 → …`）に 1 本の連続したリボンとしてつなぎます。

- **どういうときに使うか:**
  - 時間差で発生させたパーティクルをつなぐ稲妻・エネルギービーム・鎖
  - 複数の制御点パーティクルを順に結ぶロープや光の帯

### Trail（`Trail`）
**各パーティクル自身の移動履歴（過去〜現在位置）** を記録し、パーティクル 1 個ごとに後ろへ軌跡リボンを作ります。

- **主なパラメーター:**
  - `MaxParticles`（`1`〜`1024`）: 同時に軌跡を保持する最大パーティクル数
  - `MaxPoints`（`2`〜`4096`）: 1 パーティクルあたりに記録する最大履歴点数
  - `MinDistance`: 新しい履歴点を追加する最小移動距離
- **どういうときに使うか:**
  - 剣閃（斬撃の軌跡）、ミサイルやロケットの煙、火花・弾丸の尾、キャラクターの移動軌跡
- **Trail を長く表示するコツ:**
  - `MaxPoints` を増やす（例: `32`〜`256` 以上。点数 × パーティクル数が増えるほど描画負荷は上がります）、`MinDistance` で点の間隔を調整する、パーティクルの `Life` を伸ばす、の 3 点を調整してください。

### Spatial（`Spatial`: `Grid` / `Knn` / `Radius`）
発生順ではなく、**3D 空間上の近接距離** に基づいて近くのパーティクル同士を接続します。

- **モード:**
  - `Knn`: 各パーティクルから `Radius` 以内にある近い順に最大 `MaxNeighbors` 個と接続
  - `Radius`: `Radius` 以内のペアをすべて接続（`MaxNeighbors` / `Budget` で上限管理）
  - `Grid`: 一様空間グリッド（`CellSize`）を使った高速な近傍探索で接続
- **どういうときに使うか:**
  - プレクサス（Plexus）／星座／SF 的なネットワーク網
  - 浮遊するパーティクル同士をランダムに結ぶ放電網・結晶メッシュ表現

### ShortestPath（`ShortestPath`）
上流の空間グラフ（`Spatial` 等）の上で、始点・終点間の **最短経路** を探索してパスを抽出します（`MaxHops`、`MaxPaths`）。

- **どういうときに使うか:**
  - 点群の中を縫うようにターゲットへ伸びる枝分かれ稲妻
  - 回路基板や神経網を伝わる信号ライン表現

### NeighborPropagation（`NeighborPropagation`）
近傍リンクを辿ってパーティクルの値（強度・太さ・色など）を反復伝播・集約します（`Radius`、`MaxNeighbors`、`Passes`、`Aggregate`、`BlendWeight`）。

- **どういうときに使うか:**
  - `Spatial` ネットワーク上を波紋のように広がるエネルギーパルスや衝撃波の伝播表現

### Filter（`Filter`）と Merge（`Merge`）
- **Filter:** 条件に合うパーティクルやエッジだけを抽出して下流へ流します。
- **Merge:** 複数の Topology 分岐を 1 つに統合します。
- **どういうときに使うか:**
  - 太いメインの `Chain` / `Trail` と細い `Spatial` 放電を 1 つの Local Topology 内で組み合わせて描画したいときなど。

---

## Ribbon レンダラー設定

Ribbon レンダラーを Topology へ割り当てると、インスペクターで次の設定を行えます。

### Ribbon Mode（面構成）
- **Single:** カメラ方向を向くビルボード帯（進行方向を軸にカメラへ正対）。軌跡・煙・光の帯の基本設定です。
- **Cross:** 直交する 2 枚の板を交差させたクロスリボン。カメラの角度に関わらず立体的な厚みを保ちたいビームや斬撃に向いています。

### UV Mode（UV の貼り方）
- **Stretch:** リボン全長に対して `U = 0.0 〜 1.0` を引き伸ばして貼ります。
- **Tile (Fixed Length):** `Tile Length (m)` ごとに `U` を繰り返します（`u = 距離 / TileLength`）。長さが伸びてもテクスチャが引き伸ばされません。
- **3-Slice (Length):** 先頭 `Head Length (m)` を `0..Head UV End`、末尾 `Tail Length (m)` を `Tail UV Start..1` の固定長として保ち、中間部分だけを `Head UV End..Tail UV Start` で伸縮させます。先端・終端のキャップが潰れないビームやレーザーに最適です。
- **3-Slice (Ratio):** 先頭割合 `Head Ratio`・末尾割合 `Tail Ratio`（`0..1`）で同様に 3 スライス分割します。

### Curve Interpolation（曲線補間）
- **Curve Interpolation（ON / OFF）:** ON にすると制御点間を Catmull-Rom スプラインで細分化（`Subdivisions`: `1`〜`16`）し、位置・幅・色・UV を滑らかに補間します。
- **どういうときに使うか:** `Trail` の `MinDistance` が大きいときや、`Chain` の制御点間隔が広く角張って見えるときに ON にすると滑らかな曲線になります。
