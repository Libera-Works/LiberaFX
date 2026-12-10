---
title: スカラー数学ノード
---

# スカラー数学ノード

時間や距離などの数値を、エフェクトの調整に使いやすい値へ変換する Float ノードです。0〜1 を繰り返す位相は **Fraction**、範囲内の値から補間量を作るなら **Inverse Lerp → Saturate → Lerp** を使います。

以下のノードはすべて、CPU グラフ・CPU の [Render Graph](render-graph.md)・GPU の [Render Graph](render-graph.md) のいずれでも使えます。GPU パーティクルのカーネルを直接編集するときは、カーネルのノード検索から GPU 版（`mod`・`frac`・`ceil`・`exp`・`smoothstep`・`remap`・`saturate`・`ease` など）を追加します。

![スカラー数学ノードの数値変化カーブ（Modulo・Fraction・Ceil・Truncate・Exp・Exp2・Smoothstep・Inverse Lerp・Saturate・Step）](../images/math/scalar-math-curves.png)

| ノード | 変化のイメージ（デザイナー向け） | 結果 |
|---|---|---|
| Modulo（剰余） | 入力の符号を保つノコギリ波（`-1.25` → `-0.25`） | `fmod(Value, Divisor)`。結果の符号は被除数と同じです。除数がゼロなら失敗します。 |
| Fraction（小数部分） | 負の値でも常に `0〜1` を繰り返すノコギリ波（`-1.25` → `0.75`） | `Value - floor(Value)`。 |
| Ceil（切り上げ） | 正の無限大（`+∞`）方向へ上がる階段状（`-1.25` → `-1`） | 正の無限大方向の整数。 |
| Truncate（ゼロ方向に切り捨て） | `0` に向かって丸める階段状（`-1.25` → `-1`、`1.25` → `1`） | ゼロ方向の整数。 |
| 指数関数 / 2の累乗（Exp / Exp2） | 最初は緩やかで、後半に向けて急激に増えるカーブ | `e^Value` / `2^Value`。 |
| 滑らかなステップ（Smoothstep） | 両端の傾きが 0 の滑らかな S 字カーブ | `t = clamp((Value - Low) / (High - Low), 0, 1)` として `t*t*(3-2*t)`。Low は High より小さくする必要があります。 |
| Inverse Lerp（逆線形補間） | Start で `0`・End で `1` を通る直線（範囲外もそのまま伸びる） | `(Value - Start) / (End - Start)`。同じ端点は失敗し、逆順の端点は使用できます。 |
| 0〜1に制限（Saturate） | `y = x` の直線を `0` と `1` で平らに止める | 値を `[0, 1]` に制限します。 |
| Step（ステップ） | `Edge` を境に `0` から `1` へ一瞬で切り替わる | Edge 未満なら `0`、Edge 以上なら `1`。 |
| イージング (Ease) | `0〜1` の進行度に 31 種のアニメーションカーブを適用 | **進行度 (0〜1)** を `[0, 1]` に制限し、31 種類のイージングカーブのどれかを適用します。 |

## イージングカーブ（Ease）

**イージング種別** で 31 種類のカーブを選び、動きの始まり方と止まり方を調整できます。

- **In**（青）：ゆっくり始まり、終わりに向けて加速します（飛び出し・着弾の直前など）。
- **Out**（橙）：勢いよく始まり、滑らかに減速して止まります（フェード・減速・UI など最もよく使います）。
- **InOut**（緑）：始まりと終わりの両方が滑らかです（ループや位置移動など）。
- **Back** と **Elastic** は `[0, 1]` の外へはみ出します（手前に引いてから動く／行き過ぎて揺れ戻る）。**Bounce** は終端で弾みます。

![Ease ノードの 31 種類のイージングカーブ一覧](../images/math/easing-curves.png)

## 範囲のリマップとエラー規則

**Inverse Lerp** の後に **Lerp** をつなぐと、入力範囲を出力範囲に変換できます。範囲を制限したい場合はその間に **Saturate** を入れます。入力はすべて有限値にしてください。オーバーフローなどの非有限の計算は `NonFinite`、Modulo と Inverse Lerp のゼロ除算は `DivideByZero` です。Smoothstep の等しい／逆順の境界は `InvalidArgument` です。アンダーフローはゼロになり得ます。

## 次に進む

- [エンジンに接続してエフェクトを再生する](production-workflow.md)。
- [表示されない・思った動きにならないときの確認](troubleshooting.md)。
- [標準ノードの働きを調べる](node-reference.md)。
