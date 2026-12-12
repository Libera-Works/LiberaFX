---
title: 広いワールドと長時間プレイ
---

[ドキュメントのトップ](index.md) · [SDK・ランタイムの詳細](engine-integration.md)

# 広いワールドと長時間プレイ

エフェクトは、ワールド原点から 100 万 m 離れた場所でも原点と同じ結果を、1 日
プレイした後でも最初の 1 秒と同じ結果を計算します。このページでは、その仕組み
と、ゲームのコードや独自エンジンで知っておくことを説明します。

## エフェクトの原点 {#the-effect-origin}

エフェクト内の値は単精度の float（有効数字およそ 7 桁）です。1,000,000.25 m
のようなワールド座標はそこに収まらないため、エフェクトは位置を **自分の原点 O
からの相対値** で持ちます。O はワールド上の倍精度の点です。

* **O はエフェクト開始時のオーナーの位置** です。エンジンが最初に送る Owner
  Matrix の平行移動を単精度に丸めた値が O になります。Owner Matrix を読まない
  エフェクトの O はワールド原点です。ゲームは開始前に別の O を選べます（後述）。
* 再生中に **O は動きません**。オーナーが動くと、エフェクトには O から見た
  オーナーの動きが届きます。この値は小さく、正確なままです。
* スポーンしたインスタンス（Spawnable Group）は、エフェクトの O を共有します。
* プールから取り出し直したエフェクトは、新しい O を持ちます。

エフェクト内では、Owner Matrix、Emitter Matrix と Draw Matrix、パーティクル
の位置、Field、カメラはすべて O からの相対値です。O から見たオーナーの動きは
オーナーがどこにいても同じなので、**遠い場所のエフェクトは、ワールド原点の同じ
エフェクトとビット単位で同じパーティクル** になります。

**つないでいない配置の行列は、O がどこでも常にワールド原点です。** 対象は、
Fluid 2D・Fluid 3D・Direct Draw・Ribbon Draw のつないでいない Draw Matrix、
Emitter Matrix と Draw Matrix の両方をつないでいないパーティクルシステム、つない
でいない Spawn Input (Matrix) のピンです。エフェクト内ではこのワールドの単位行列
は −O の平行移動で、単精度で正確に表せるため、エンジンが O を足し戻すとビット単位
でワールド原点になります。パーティクルシステムで片方の行列だけをつないだ場合、もう
片方はシステム自身の空間どうしをつなぐ行列で、そこでの単位行列のままです。Owner
Matrix → Emitter Matrix で Draw Matrix をつながなければ、パーティクルは放出された
場所に描かれます。オーナーについて行かせるには、
[エフェクトをワールドに置く](authoring.md#world-placement) のとおり
**Owner Matrix** をつなぎます。

## World Position プロパティ {#world-position-properties}

Game I/O の **入力プロパティ** と **出力プロパティ** で **種類** を
**World Position** にすると、ワールド座標の点（Vector3 と同じ 3 つの値）を
やり取りします。ゲームは絶対ワールド座標を書き込み、読み取ります。エフェクト内
では O からの相対値になるので、**Value** ピンはエフェクトの近くの Vector3 で
す。ターゲットや着弾点など、ゲームがワールドで測る位置に使います。普通の
**Vector3** はそのまま渡るので、オフセット・向き・色に使います。

## エフェクト間の Field

World Field には独自の原点 F があります。既定では最初のエフェクトの O、または
ゲームが設定した位置です。各エフェクトは倍精度で計算したオフセット O − F で
Field のデータをやり取りします。数 m 離れた 2 つのエフェクトは、ワールド原点で
も 100 万 m 先でも同じようにお互いを見ます。ゲームからの Field 形状・問い合わせ・
物理イベントは、これまでどおりワールド座標です。

## 長時間プレイ {#long-play}

時間は正確に保たれます。ランタイムは時間を 1/705,600,000 秒単位のティック
（24〜240 Hz の一般的なフレームレートや 44.1/48 kHz の音声がすべて割り切れる
単位）で数え、ノードが読む所で初めて秒に変換します。

* 長さがフレームの整数倍（たとえば 2/60 秒）の **Delay**、Signal タイムライン
  のキー、**Life Time** は、どれだけ長くプレイしてもちょうどそのフレームで終わ
  ります。
* フェーズ時間・経過時間・「〜からの時間」はティックで差を取るので、何時間・何
  日たっても正確です。
* エフェクトの絶対時間を出力するノードは float を返します。1 日たつと、float は
  1 ms 違う時刻を区別できません（約 8 ms 刻みになります）。精度が必要なものに
  は、フェーズ時間・経過時間・Delay を使ってください。

## ゲームのコード向け

* エンジンのコンポーネントでは何もする必要はありません。Unreal・Unity・Godot
  はエフェクトの開始前にオーナーを送り、エフェクトを O に置きます（Unreal は倍
  精度のカメラ相対。Unity と Godot は [エンジンごとの違い](engine-differences.md)
  を見てください）。
* O は最初の更新で決まり、変わりません。Owner Matrix を読まない遠くのエフェクト
  は O がワールド原点のままで、ワールド座標で計算します。原点から遠くで再生する
  エフェクトには Owner Matrix をつないでください。
* O を自分で選ぶには（たとえばレベルの区画の固定点）、再生 **前** にコンポーネン
  トを呼びます。Unreal は `SetEffectOrigin(WorldPosition)`（Blueprint から呼べま
  す）、Unity は `SetEffectOrigin(Vector3)`、Godot は `set_effect_origin(Vector3)`
  です。Owner Matrix を読むエフェクトに効き、以降の再生にも残り、
  `ClearEffectOrigin` / `clear_effect_origin` で外せます。
* **World Position** プロパティには絶対ワールド座標を送ります。

## 独自エンジン向け

C ABI で原点を扱えます。

| 関数 | 用途 |
| --- | --- |
| `libera_spawnable_host_set_owner_matrix(host, m[12])` | オーナーのワールド変換。ホスト座標・倍精度の 3x4 行優先行列（平行移動は 3・7・11）。開始前の最初の呼び出しで O が決まります。 |
| `libera_spawnable_host_set_origin(host, position[3])` | 開始前に O を明示的に決めます（ホスト座標）。O が決まった後は `LIBERA_BUSY`、Owner Matrix を読まないエフェクトでは `LIBERA_NOT_READY`（O はワールド原点のまま）。 |
| `libera_spawnable_host_get_origin(host, effect[3], host[3], &fixed)` | エフェクト座標とホスト座標の O。 |
| `libera_effect_world_set_field_origin` / `libera_effect_world_get_field_origin` | World Field の原点 F（ホスト座標）。 |

エフェクトがエフェクト空間で出力するもの（パーティクルのスナップショット、描画
記述、Draw Matrix と Emitter Matrix、リボン、メタボール、流体の領域、GPU パーテ
ィクルのユニフォーム）はすべて O からの相対値です。*EffectToHost × Translate(O)*
で配置し、カメラからの相対変換を倍精度で `(O − カメラ) + 相対値` と組み立ててか
ら、一度だけ float に丸めます。`renderViewFromHost` と
`convertRenderOutputsToHost` には O（引数 `effectOrigin`）を渡し、カメラと描画
位置が倍精度で原点をまたぐようにします。Point Set 用のエンジンのメッシュ・スプ
ライン・外部の点は、オーナーやメッシュのローカル空間で渡すので原点は不要です。

## 次のステップ

* [時間と決定性](time-and-determinism.md)：ビット単位で再現すること。
* [Game I/O](game-io.md)：入力プロパティと出力プロパティ。
* [SDK・ランタイムの詳細](engine-integration.md)：座標と単位。
