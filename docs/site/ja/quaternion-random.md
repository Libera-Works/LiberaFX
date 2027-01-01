---
title: クォータニオンとシード付き乱数
---

# クォータニオンとシード付き乱数

方向を回したり、姿勢を補間したりするときは Quaternion、パーティクルの初期位置や方向に再現可能なばらつきを加えるときはシード付き Random を使います。

クォータニオンのノードは、Particle のグラフ（CPU と GPU）・Graph Group・GPU の Render Graph で使えます。GPU では通常のベクトル計算になり、結果は CPU と約 5 桁まで一致します。軸が 0 の **Quaternion Axis Angle** は回転なしになります。自分で軸を 0 にしたときは、カードにそう表示されます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 表現と回転規約

クォータニオンは **Vector4 の XYZW 順**に扱い、ハミルトン積を使います。
単位回転は `(0,0,0,1)` です。一般の4次元ベクトルをつないでも有効な回転とは限りません。
構築には **クォータニオン XYZW 合成**または**オイラー角からクォータニオン**を使い、
vector3→vector4 変換で回転を作らないでください。
成分の取得には **Vector4 分解** の名前付き X/Y/Z/W ピンを使えます。
ベクトルの回転は暗黙には行わず、**クォータニオンでベクトル回転**を使います。

角度はすべて **度（degrees）で、ラジアンではありません**。
オイラー角は `(RollX, PitchY, YawZ)` で、
**Transform** ノードの Rotation や **Transform を分解**（Decompose Transform）と同じ規約（列ベクトル）です。

`R = Rz(Yaw) * Ry(-Pitch) * Rx(-Roll)`

- オイラー角 `(90,0,0)`：`(0,1,0)` → `(0,0,-1)`
- オイラー角 `(0,90,0)`：`(1,0,0)` → `(0,0,1)`
- オイラー角 `(0,0,90)`：`(1,0,0)` → `(0,1,0)`

一方、軸角は通常の**右手系の正方向**です。正の Roll/Pitch と同じ回転を
+X/+Y 軸の軸角で作る場合は角度を反転します。+Z 軸は Yaw と同じ符号です。

| ノード | 入力と既定値 | 出力・意味 |
|---|---|---|
| クォータニオン単位回転（Quaternion Identity） | なし | 単位回転 `(0,0,0,1)` |
| クォータニオン XYZW 合成（Quaternion Compose XYZW） | X/Y/Z = 0、W = 1（4つの Scalar） | XYZW の構築。自動正規化なし |
| クォータニオン正規化（Quaternion Normalize） | Quaternion = 単位回転 | 正規化。非常に大きい／小さい有限値にもスケーリングで対応 |
| 共役クォータニオン（Quaternion Conjugate） | Quaternion = 単位回転 | `(-X,-Y,-Z,W)`。自動正規化なし |
| 逆クォータニオン（Quaternion Inverse） | Quaternion = 単位回転 | `conjugate(q)/dot(q,q)`。非単位長にも対応 |
| クォータニオン乗算（Quaternion Multiply） | A/B = 単位回転 | `A*B`。**B が先、A が後**。自動正規化なし |
| オイラー角からクォータニオン（Quaternion From Euler） | Roll/Pitch/Yaw = `(0,0,0)` 度 | 上記の規約の XYZW |
| クォータニオンからオイラー角（Quaternion To Euler） | Quaternion = 単位回転 | Decompose Transform と同じ標準形のオイラー角（度）。元と同じ数値になるとは限りません |
| 軸角からクォータニオン（Quaternion Axis Angle） | 軸 = `(0,0,1)`、角度 = 0 度 | 軸を正規化し、単位長の XYZW を生成 |
| クォータニオン球面補間（Quaternion Slerp） | 開始/終了 = 単位回転、T = 0.5 | 両端を正規化し T を `[0,1]` に制限。最短回転。内積 >= 0.9995 では正規化線形補間 |
| クォータニオンでベクトル回転（Quaternion Rotate Vector） | Quaternion = 単位回転、Vector = `(1,0,0)` | 正規化した姿勢で Vector3 を回転。移動・拡縮なし |
| クォータニオン（Quaternion） | 値 = `(0,0,0,1)` | XYZW で入力する固定の回転。エフェクトのコンパイル時に正規化します。ゼロはコンパイルエラー |
| クォータニオンを行列に（Quaternion To Matrix） | Quaternion = 単位回転 | 3x3 の回転行列（先に正規化。ゼロのクォータニオンは単位行列）。移動を足すには **3x4 行列に変換**（To Matrix 3x4）。**Orient Axes**、**Matrix Multiply**、**方向を変換**（Transform Direction）につなげます |

クォータニオンではなく**行列**でベクトルを回すには、**方向を変換**（行列のグループ）を使います。
行列の回転とスケールを掛け、平行移動は無視します（w = 0）。スケールも掛かるので、回転だけにしたいときは
純粋な回転の行列を使ってください。

Normalize・Inverse・To Euler・Slerp・Rotate Vector にゼロクォータニオンを
CPU で渡すとエラーになります。Axis Angle は、軸が 0 なら回転なしになります。
Compose・Conjugate・Multiply は生の代数演算で、
ゼロを生成できますが、それが有効な回転になるわけではありません。
共役が逆クォータニオンと一致するのは単位長の場合だけです。
ジンバルロック時は Decompose Transform と同様に Roll = 0 とし、等価な Yaw を求めます。
Decompose Transform には **Rotation（Quaternion XYZW）** 出力もあり、Rotation を Quaternion From Euler したもの（TRS でない行列では単位回転）を CPU・GPU の Particle グラフ・GPU Render Graph で返します。
符号の標準化はせず、`q` と `-q` は同じ回転です。
ちょうど180度では最短経路が2つあり、端点表現で選択が変わり得ます。

全入力は有限値が必要です。非有限入力・演算結果や表現できない大きさの逆数は
エラーとなり、単位回転に置き換えません。アンダーフローでゼロになることは
あります。非常に大きい値の積はあふれ得るため、姿勢なら先に正規化してください。

## 状態を持たないシード付き乱数

![クォータニオン回転・SLERP とシード付き乱数（球面上 / 球内部）のイメージ](../images/diagrams/quaternion-random-visual.png)

すべての Random ノードに **Seed（シード）**と**Sample Index（サンプル番号）**があり、
既定値はいずれも0です。いずれも **Scalar ピンで `0`〜`4294967295` の整数値**を受け取ります。
小数・負数・範囲外は丸めたり循環させずエラーになります。
Int32 からは明示的に **Int32→Scalar** を通してください。

<a id="unconnected-seed"></a>
**つながないとき**は 2 つのピンが自動で決まるので、Random ノードは置くだけで使えます。

* **Seed**：Particle の **Spawn**・**Update** ステージ（CPU と GPU）と、**Render Graph** では、つながっていない Seed は **パーティクルのシード** になり、パーティクルごとに違う値が出ます。ノードには数値の代わりに **パーティクルのシード** と表示されます。それ以外の場所（Effect Graph、Emission、Spawnable Group、Custom Topology、Point Attributes）では入力した Seed を使います。Effect Graph・Emission・Spawnable Group では、その Seed にエフェクトのインスタンスのシードを混ぜるので、置いたものや生成されたものごとに違う値になります（インスタンスシードが同じなら、同じ値になります）。
* **Sample Index**：Seed がつながっていないとき、**0** のままの Sample Index はノード自身の ID から作った番号になり、同じグラフの 2 つの Random ノードが同じ値になりません。ID はエフェクトと一緒に保存されるので、保存・読み込みのあとも、どのエンジンでも、ほかのエフェクトの中に置いたときも、同じ値です。0 以外を入力したときはその番号を使います。

**Seed をつないだ** Random ノードは、つないだとおりに動きます（自動で決まるものはありません）。2 つのノードでパーティクルごとに同じ値を使いたいとき（Spawn で決めたサイズを Update でも使うなど）は、両方に **同じ 0 以外の Sample Index** を入力します。すべてのパーティクルで 1 つの値にしたいときは、Seed に定数をつなぎます。

<a id="node-seed"></a>
**Node Seed（ノードシード）**（0〜65535 の整数、既定は 0、入力ピンもあります）は、そのノード専用の乱数列を選びます。ノードシードだけが違う 2 つの Random ノードは違う値になり、同じノードシードなら同じ値に戻ります。Seed の代わりにはなりません。つながっていない Seed は引き続きパーティクルのシードなので、パーティクルとインスタンスのシードにも従います（[GPU の乱数](gpu-particles.md#random) を見てください）。

| ノード | その他の入力・既定値 | 出力 |
|---|---|---|
| スカラー乱数（Random Scalar） | 最小 = 0、最大 = 1 | 範囲内の Scalar |
| 整数乱数（Scalar）（Random Integer (Scalar)） | 最小 = 0、最大 = 10 | **両端を含む**整数値の Scalar（32ビット整数範囲の端点） |
| 3D ベクトル乱数（Random Vector3） | 最小 XYZ = `(0,0,0)`、最大 XYZ = `(1,1,1)` | 成分別ストリームによる直方体内の値 |
| 単位球面上の乱数（Random Unit Sphere） | なし | Z・方位角の等面積標本化による単位方向 |
| 単位球内の乱数（Random In Sphere） | なし | 立方根の半径による体積を考慮した単位球内の位置 |

最小・最大が逆なら入れ替え（Vector3 は成分ごと）、同じ値ならその値になります。Random Integer の範囲は整数だけです。Int32 のピンにつなぐときは **Scalar→Int32（ゼロ方向に切り捨て）** で変換してください。乱数は見た目のためのもので、セキュリティ用途には使えません。

### 再現性と限界

結果は **Seed** と **Sample Index** だけで決まります。隠れた乱数の状態はないので、フレームや評価順に関係なく、同じ入力なら同じ値になります。パーティクルのシードは一生変わらないので、Update に置いたつながっていない Random ノードは、そのパーティクルに毎ステップ同じ値を返します。時間が進むだけでは新しい値になりません。小数の Time をそのまま Sample Index につながないでください。

同じ Seed と Sample Index の Random ノードは同じ値を返します。無関係な値には Sample Index を 0 のままにする（または別の番号を入力する）ようにしてください。プラットフォームによって最後の数ビットが変わることがあります。

## 小さな制作例

- 軸角とベクトル回転で `(1,0,0)` を +Z 周りに90度回します。
  結果は約 `(0,1,0)`。エンジン Transform や4成分への型変換とは別です。
- 2つの姿勢を From Euler → Slerp → To Euler で補間して、
  **Transform** ノードの Rotation のようにオイラー角を受け取る入力へ渡します。方向の回転なら XYZW のまま使えます。
- Particle の生成ステージに単位球内の乱数を置き、Seed と Sample Index はつながずに、
  出力をパーティクルの Position につなぎます。パーティクルはそれぞれ別の位置から始まり、再生のたびに同じ位置になります。
  Random ノードは値を計算するだけで、それだけでパーティクルが生まれるわけではありません。

## 次に進む

- [エンジンに接続してエフェクトを再生する](production-workflow.md)。
- [表示されない・思った動きにならないときの確認](troubleshooting.md)。
- [標準ノードの働きを調べる](node-reference.md)。
