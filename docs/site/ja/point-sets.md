---
title: Point Set
---

[ホーム](index.md) · [エディターリファレンス](editor-reference.md)

# Point Set：5 分で形からパーティクルを出す

球の表面で生まれ、法線の方向へ飛ぶパーティクルを作ります。Point Set ビューアーで球の点を確かめ、同じ点が World Field と Topology にも使えることを見ます。すべて同梱サンプルで進められ、アセットのインポートは不要です。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## Point Set とは

**Point Set** は、名前の付いた点の集まりと、各点が持つ値（**位置**・**法線**・**接線**・**UV0**・**UV1**・**色**）です。メッシュの Point Set は三角形も持つので、表面に均等にパーティクルを散らせます。

点は、Point Set Output の **ソース** につないだノードから来ます。

| ソース | 点 |
| --- | --- |
| **Procedural Model** | エディターで作る形（球・トーラス・ノットなど）。 |
| **Procedural Spline** | エディターで作る曲線。[曲線を使う](#use-a-curve)を参照してください。 |
| **Engine Mesh** / **Skeletal Mesh** | ゲームエンジンのスタティックメッシュ / スキンメッシュ。[エンジンのメッシュを使う](#use-engine-meshes)を参照してください。 |
| **パーティクルの点**（Particle Points） | このエフェクト内の CPU パーティクルシステムの生きているパーティクル。三角形はありません。読む側には 1 フレーム前の値が見えます。 |
| **Topology Points** | ◆ トポロジーの線。線上の各点が点に、各線分がプリミティブになるので、表面で選ぶと線に沿って均等にパーティクルが散らばります。読む側には 1 フレーム前の値が見えます。 |

Point Set は新規ドキュメントのカードの 1 つ、**Attribute Graph** に置きます。**Point Set Output** が Point Set に名前（ファイル内で重複不可）を付け、ほかのグラフはその名前で参照します。

| ルート | Point Set を読むもの |
| --- | --- |
| Attribute → 放出 | パーティクルの Spawn ステージの **Point Set Sample** |
| Attribute → Field → 放出 | 点を集める World Field（Point Set Output にタグを付ける） |
| Attribute → Topology → 放出 | Point Set の名前を指定した Topology グラフの **ソース** と **Topology Points** |
| Attribute → Field → Topology → 放出 | 覚える World Field を指定した Topology のソース |

## 1. サンプルを開く（1 分）

1. `Assets/Samples/CpuMeshSurface.lfxproj` を開き、**ファイル → 名前を付けて保存** で自分用のコピーを作ります。
2. **Attribute Graph** カードを開きます。**Procedural Model**（球）が **Point Set Output**「**Sphere**」につながっています。

[![Attribute Graph：プロシージャルの球を Point Set Output「Sphere」へつないだ例](../images/editor/point-set-attribute-graph-ja.png)](../images/editor/point-set-attribute-graph-ja.png)

どの Procedural Model でも使えます。エディターで球をトーラスやノットに変えると、パーティクルもそれに従います。

## 2. 点を確かめる（1 分）

**Point Set Output** をダブルクリックします。Point Set ビューアーは、左に点の 3D 表示、右に全点の値の表を出します。**表示** で **点** と **三角形** を切り替え、**時刻 (秒)** でアニメーションする Procedural Model のその時刻の形を表示します。上の行には点と三角形の数、表面積が出ます。表の行を選ぶと、その点が 3D 表示で強調されます。

ビューアーが開くのは、Procedural Model・Engine Mesh・Skeletal Mesh（基本ポーズ）のときです。パーティクルの点と Topology Points はエフェクトの実行中にしか存在しないので、ビューアーはありません。

[![Point Set ビューアー：球の点・法線・UV チェッカーとアトリビュートの表](../images/editor/point-set-viewer-ja.png)](../images/editor/point-set-viewer-ja.png)

## 3. 表面から出す（2 分）

1. **Effect Graph** に戻り、パーティクルシステム **Radial burst** を開いて、**Spawn** ステージを開きます。
2. **Place on the surface** は **Point Set Sample** です。**Point Set** は **Sphere**、**選び方** は **表面（面積で選ぶ）** です。新しいパーティクルごとに表面の場所を 1 つ選び、大きな三角形ほど多く選ばれます。
3. **Surface attributes**（**Read Point Attributes**）が、その場所を **位置**・**法線**・**UV0**・**色** にします。
4. **Move with the emitter**（**Transform Point**）が位置を Emitter 行列で動かし、法線が外向きの速度を決めます。

[![パーティクルの Spawn ステージ：Point Set Sample → Read Point Attributes → Transform Point → Spawn 出力](../images/editor/point-set-emitter-ja.png)](../images/editor/point-set-emitter-ja.png)

プレビューを再生すると、パーティクルが球の表面から飛び出します。**選び方** を **頂点** にすると点そのものから出ます。**インデックス**（0 以上）を指定すると、ランダムではなくその三角形や頂点を選びます。−1 でランダムです。**乱数の系列** が同じなら、Spawn と Update で同じパーティクルに同じ場所が選ばれます。

### 形の一部から出す

ソースと **Point Set Output** の間に **Point Set Weight** を入れます（ソース → Point Set Weight → Point Set Output。1 つの Point Set に 1 つまで）。点ごとの選ばれやすさが変わります。

* **アトリビュート** と **チャンネル** で値を選びます。たとえば **色**・**X / R / U** で頂点カラーの赤、**位置**・**Y / G / V** で高さです。
* **Low（重み 0）** と **High（重み 1）** で、その値を 0〜1 の重みにします（High は Low 以上）。三角形の重みは、面積 × 3 つの角の重みの平均です。
* **Low** と **High** を同じ値にするとマスクになり、その値以上の点だけから出ます。位置 Y で Low = High = 0.01 にすると上半分だけから出ます。

* **Skeletal Mesh** の場合だけ、**ボーン（スキンウェイト）** を選び、`Hand_L*, Forearm_L` のようにボーンを並べます（`*` で終わる名前は前方一致）。各点の重みはそのボーンへのスキンウェイトなので、キャラクターの一部分から出て、動きにも追従します。

Point Set ビューアーには **Weight** 列が出ます（エンジンのスキンが必要なボーングループを除く）。すべての重みが 0 のときは重みなしと同じに選ぶので、エフェクトは出続けます。Skeletal Mesh は基本ポーズの値で重みを決めます。

## 4. さらに：Field と Topology（1 分）

`Assets/Samples/CpuPointSetFieldTopology.lfxproj` を開きます。4 つのグラフを順につないだサンプルです。

1. **Attribute Graph**：トーラスを Point Set「**Torus**」にし、`Libera.Seeds` タグを付けます（Point Set Output を選び、グラフ右上の **タグ**）。**Topology Points** がトポロジー「**Lattice**」を Point Set「**Lattice Lines**」に戻します。
2. **World Field**：**Seeds**（**Collect Libera Particles**）がエフェクトから 3 以内の `Libera.Seeds` の点を集め、**入ったものを覚える** で保持します。
3. **World Topology**：ソース「**Seeds**」を **Nearest neighbours**（Spatial）に通し、**◆ Lattice** として出力します。ルートの **リボン描画** がそれを描きます。
4. **Effect Graph**：火花の Point Set Sample が **Lattice Lines** を読み、格子に沿って生まれます。

[![ルートサンプルの Attribute Graph：トーラスの Point Set と Lattice の Topology Points](../images/editor/point-set-route-attribute-ja.png)](../images/editor/point-set-route-attribute-ja.png)

[![ルートサンプルの World Field：Seeds が Libera.Seeds の点を集めて覚える](../images/editor/point-set-route-field-ja.png)](../images/editor/point-set-route-field-ja.png)

[![ルートサンプルの World Topology：ソース Seeds → Nearest neighbours → 出力 Lattice](../images/editor/point-set-route-topology-ja.png)](../images/editor/point-set-route-topology-ja.png)

短いルートにもそれぞれサンプルがあります。

* `CpuPointSetField.lfxproj`：Attribute → Field。火花が球の殻を通る間だけ光ります。
* `CpuPointSetTopology.lfxproj`：Attribute → Topology。球の点を近い点とつなぎ、その線に沿って火花が生まれます。
* `CpuParticlePoints.lfxproj`：**パーティクルの点**（Particle Points）。あるシステムの生きているパーティクルを、別のシステムの Point Set にします。

<a id="use-a-curve"></a>
## 曲線を使う

**Procedural Spline** は、エンジンなしで曲線を作ります。点は曲線の knot、プリミティブは knot の間のセグメントです。

* **曲線**：**Catmull-Rom** はすべての knot を通ります。**Bezier** は、knot のハンドル（knot からのずれ `arrive` と `leave`）でセグメントの形を決めます。
* **閉じる**：最後の knot から最初の knot へ戻るセグメントを足します。
* **Knots**：JSON の配列です。必要なのは `position` だけです。ほかに `arrive`、`leave`、`up`（そこで曲線の法線が向く方向）、`roll`（曲線を軸にした回転、ラジアン）、`scale` を持てます。例：`[{"position":[-2,0,0]},{"position":[0,1,0]},{"position":[2,0,0]}]`

セグメントは長さで選ばれます。そのため **Point Set Sample** の **表面** で、曲線全体に均等にパーティクルが散らばります。位置（Location）で読むと、次の値が得られます。

| 値 | 中身 |
| --- | --- |
| **位置** | 曲線上の点 |
| **接線** | 曲線に沿った向き |
| **法線** | 曲線を横切る向き（ねじれません） |
| **UV0** | x：曲線全体のどこか（0〜1）、y：セグメント内のどこか |
| **UV1** | x：始点からの長さ、y：ロール |

CPU パーティクルでも GPU パーティクルでも、曲線は同じように読めます。

### Knot を編集する

**Point Set Output** をダブルクリックするとビューアーが開きます。Procedural Spline では **表示** で **Knot** と **セグメント** を切り替えられ、knot を編集できます。

* **表で：** Position、Up、Roll、Scale のセル（Bezier の曲線では Arrive と Leave も）をダブルクリックし、値を入力して Enter を押します。Esc で取り消します。
* **3D ビューで：** knot や Bezier のハンドルをドラッグすると、画面に平行な面の中で動きます。何もないところをドラッグすると視点が回り、ホイールで拡大・縮小します。knot やセグメントをクリックすると、その行が選ばれます。
* **Knot を追加** は、選んだ knot のセグメントの中間に knot を足します（選んでいなければ最後の knot の後ろ）。**Knot を削除** は選んだ knot を削除します。曲線には knot が 2 個以上残ります。

編集はすべてノードの Knots に書き込まれ、元に戻せます。選んだ knot には、そこでのフレーム（法線が赤、従法線が緑、接線が青）が表示されます。曲線に沿った小さな赤い線は、法線の向きの変化を示します。

[![Procedural Spline の Point Set ビューアー：曲線と knot、選んだ knot のフレーム、knot の表](../images/editor/point-set-curve-viewer-ja.png)](../images/editor/point-set-curve-viewer-ja.png)

ゲームエンジンの曲線と、曲線に沿ってパーティクルを動かすノードは、このあと追加します（[issue #105](https://github.com/Libera-Works/LiberaFX/issues/105)）。

<a id="use-engine-meshes"></a>
## エンジンのメッシュを使う

* **Engine Mesh** はエンジンのスタティックメッシュ（Unreal のスタティックメッシュ、Unity のメッシュ、Godot のメッシュリソース）を指定します。ほかのエンジンアセットと同じようにバインドし、再生時にエンジンがメッシュを渡します。エディターでは、エンジン接続でエンジンがつながっている間、Point Set ビューアーに表示されます。
* **Skeletal Mesh** はスキンメッシュを指定します。そのアセットを表示しているスキンメッシュのポーズに追従します。Unreal ではエフェクトのアクターにある Skeletal / Poseable Mesh コンポーネント、Unity ではエフェクトのオブジェクトかその子にある Skinned Mesh Renderer、Godot ではスケルトン付きの MeshInstance3D（プレイヤーの親の下を先に、次にシーン全体を探します）です。点は読むときにスキニングされるので、CPU パーティクルでも GPU パーティクルでも使えます。モーフターゲット（Unreal のモーフターゲット、Unity / Godot のブレンドシェイプ）にも追従し、その重みでスキニングの前に点が動きます。面積による選び方と重みは基本ポーズで決まります。
* ビルド後のゲームで CPU アクセスできないメッシュ：Unreal と Unity はエディターでメッシュをベイクします（Unreal はコンポーネントの **Bake Point Set Meshes**、Unity はバインディングアセットに保存）。ビルドしたゲームはメッシュを読まずに済みます。

## うまくいかないとき

* **ダブルクリックするとステータスバーに「…Procedural Model か Engine Mesh をつないでください」と出る**：Point Set Output の **ソース** に Procedural Model・Engine Mesh・Skeletal Mesh がつながっていません（パーティクルの点と Topology Points にはビューアーがありません）。
* **「…names both a Field and a Point Set」**：Topology のソースは両方から名前を探します。どちらかの名前を変えてください。
* **Engine Mesh からパーティクルが出ない**：エンジン側でアセットがバインドされているか確認します。Skeletal Mesh の場合は、そのアセットのスキンメッシュが、エンジンが探す場所（上記）にあるか確認します。
* **Topology Points のエラー**：Topology Points が読めるのは、CPU パーティクル・覚える Field・メッシュの Point Set から作ったトポロジーです。GPU パーティクルのトポロジー、リボン点リスト / 点履歴のトポロジー、合成を含むトポロジー、別の Topology Points から作ったトポロジーは読めません。
