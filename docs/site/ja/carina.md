---
title: LIBERA FX Carina
---

[ドキュメントのトップ](index.md) · [エフェクトが動くしくみ](how-effects-run.md) · [用語集](glossary.md)

# LIBERA FX Carina

> **対象:** コードを書いたことがないアーティストと、Git でエフェクトをレビューするプログラマー向けです。エディターだけでエフェクトを作る場合、このページの内容を知る必要はありません。

Carinaは、船の竜骨という意味です。LIBERA FXのエフェクトは、全部この上に立っています。ここから、自由な航海が始まります。

**LIBERA FX Carina** は、エディターと各エンジンのあいだに立つ言語です。エディターのグラフは Carina のテキストを表示したもので、コンバーターはこのテキストから `.lfxp` パッケージを作ります（全体の流れは[エフェクトが動くしくみ](how-effects-run.md)を参照してください）。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 最初の数行を読んでみる {#first-lines}

1 行を 1 つのノード、括弧の中の名前をワイヤーとして見るだけで、グラフが何をしているかを読み取れます。

次の 6 行は、同梱サンプル `HitFlash`（ヒットした瞬間に光って消えていくフラッシュ）の一部です。

```text
time = time()
oneHitEveryTwoSeconds = time * 0.5
timeSinceTheHit01 = fraction(oneHitEveryTwoSeconds)
fadeSpeed = timeSinceTheHit01 * -12
hitPulse10 = exp(fadeSpeed)
flashRed = hitPulse10 * 3
```

まずは後ろの 2 行だけを見てみます。

- `hitPulse10 = exp(fadeSpeed)` は、ヒットした瞬間に明るくなり、そこからしだいに暗くなる減衰カーブです。
- `flashRed = hitPulse10 * 3` は、その明るさを強めて、ヒット直後に強く光ってから消えていく値を作ります。

次に、その前にある 4 行を上から順に読みます。

- `time = time()` は、エフェクトの経過時間を取り出します。
- `oneHitEveryTwoSeconds = time * 0.5` は、時間の進みを半分にして、2 秒ごとに 1 進むようにします。
- `timeSinceTheHit01 = fraction(oneHitEveryTwoSeconds)` は、小数部分だけを取り出し、2 秒ごとに `0` から `1` へ繰り返します。
- `fadeSpeed = timeSinceTheHit01 * -12` は、その `0`〜`1` の値をマイナスの範囲に変え、`exp` ですばやく減衰させます。

どの行も、決まりは 4 つだけです。

- **1 行が 1 つのノード**に対応します。
- **`=` の前の語**が、そのノードの名前です（`hitPulse10` や `flashRed` など）。
- **`=` の後ろの呼び出し**が、どの種類のノードかを表します（`time()`、`fraction(...)`、`exp(...)`、`*` など）。
- **括弧の中の名前**（または演算子の横の名前）が、その名前のノードからつながるワイヤーです（たとえば `exp(fadeSpeed)` の `fadeSpeed`）。

## 値と名前 {#values}

値・名前・ピンの書き方が分かれば、グラフのどの行でも読めるようになります。

- **数値**はそのまま書きます（例：`1.6`）。
- **ベクトル**は丸括弧で囲みます（例：`(0, 7.4, 0)`）。
- **ほかの値から作るベクトル**は `vector2(x, y)`、`vector3(x, y, z)`、`vector4(x, y, z, w)` です（例：`vector3(sideways, 0, forward)`）。
- **1 つの数値**は、型や呼び出し名では `Scalar` と書きます（例：`input Scalar`、`randomScalar(...)`）。
- **真偽値**は `true` と `false` です。
- **文字列**はシングルクォートで囲みます（例：`'additive'`）。
- **選択肢**は先頭にドットを付けます（例：`.Loop`）。
- **引数**は順番で渡すことも、ピン名を付けて渡すこともできます（例：`rate: 160`、`clamp(speed, min: 0, max: 5)`）。最初のテスト版が `a:`、`b:`、`c:` と書いたファイルも開けます。保存すると、今の名前で書かれます。
- **引数の中の計算**は、テキストではそれぞれ 1 つのノードです。エディターでは `time * 0.5 + 1` のように[値の欄に書けます](authoring.md#formulas)。プロジェクトファイルには計算ごとに 1 行が入り、どの欄のものかは `"layout"` に入ります。
- **ほかのノードの数値**は `limits.max` と書きます。カード `limits` の **Max** の値を読みます。同じ名前の出力があるときは、出力を読みます。
- **複数の出力があるノード**は、ドットで出力を指定します（例：`particleAttributes.velocity`）。ドットを省くと、最初の出力を読みます。
- **スペースを含む名前**はバッククォートで囲みます（例：`` `Glow material` ``）。
- **名前付きリルート**は名前だけです。`` `Wind speed` = speed `` で値に別の名前が付き、ほかの行から `` `Wind speed` `` で読めます。読む側に置いたカードはコードには出ず、`"layout"` に入ります。
- **四則演算**の `+`・`-`・`*`・`/` は、それぞれ 1 つのノードです。それ以外のノードは名前で呼び出します。各ノードの呼び出し名は、保存したプロジェクトファイルで確認できます。
- **読み取れる値を持たないノード**には、先頭の名前も `=` も要りません。同じ種類がいくつもあるときは、`outputProperty2 = outputProperty(...)` のように名前が付きます。

## 出来事に反応する：on {#on}

イベントと処理は `on` ブロックにまとまるため、値の定義と順番に動く処理を一目で見分けられます。

同梱サンプル `CpuFountain` の `Spawn` ステージの例です。

```text
spawn = particle.stageEvent()
on spawn {
  particle.write(position: emitterPosition, velocity: upwardVelocity, color: initialTint, size: glowDiameter, life: particleLifetime)
}
spread = multiplyVector3(deterministicRandomDirection, (1.6, 0.8, 1.6))
upwardVelocity = addVector3(spread, (0, 7.4, 0))
particleLifetime = 1.6
```

- **`on` の外**では、行の順番に意味はありません。ここは値の定義なので、この例のように下にある名前を上の行で使えます。`particle.write(...)` が参照している `upwardVelocity` と `particleLifetime` は、どちらも `on` ブロックより下に書かれています。
- **`on` の中**では、イベントが起きたときに処理が上から下へ順番に実行されます。`particle.write(...)` は値を返すのではなく書き込みを行うノードなので、前に名前は要りません。

## 入力・出力・グループ {#groups}

グループは呼び出す側では 1 行のノードとして見え、グループ側では入力と出力がはっきり示されます。

同じ `CpuFountain` サンプルにあるグループ `normalizeAge` の中身です。

```text
Age : input Scalar = 0
Life : input Scalar = 1
safeLife = max(Life, 1E-06)
ageLife = Age / safeLife
clamp01 = clamp(ageLife)
output `Normalized Age` = clamp01
```

外側のグラフで、このグループを使う行は次のとおりです。

```text
normalizeAge = group(Age: particleAttributes.age, Life: particleAttributes.life)
```

- `Age : input Scalar = 0` と `Life : input Scalar = 1` は、グループの入力ピンと型、既定値を表します。
- **型を書くのは、入力と、ゲームから来る Signal だけです。** それ以外の行の型は、ノードとワイヤーから自動的に決まります。
- ``output `Normalized Age` = clamp01`` は、グループの計算結果を外部へ出力します。
- 外側のグラフでは `group(...)` でグループを呼び出し、入力ピンに名前で値をつなぎます。

## テキストが置かれている場所 {#file}

どのエフェクトでも、プロジェクトファイルを直接開いて Carina の行を確認できます。

`.lfxproj` ファイルは 1 つの JSON ファイルです。中の `"graphs"` に、各グラフが行の名前のパス（例：`"Fountain/update/normalizeAge"`）で入っています。

1 つのグラフには次の項目があります。

| 項目 | 中身 |
| --- | --- |
| `"code"` | グラフの Carina の行です。 |
| `"layout"` | 画面上のカードの位置とタイトルです。見た目だけで、動かしても挙動は変わりません。位置のない行は自動で並びます。 |
| `"data"` | 1 行に収まらないカーブやテーブルです。Carina の行では `x: @` の形で参照します。 |
| `"comments"` | グラフのコメントです。 |
| `"ids"` | ゲーム側が参照するノードの識別子を保ちます。手動で編集しないでください。 |

`.lfxproj` ファイルの中のグラフの例です。

```json
"Fountain/update/normalizeAge": {
  "code": [
    "Age : input Scalar = 0",
    "Life : input Scalar = 1",
    "safeLife = max(Life, 1E-06)"
  ],
  "layout": { "safeLife": { "x": 330, "y": 0, "title": "Safe life" } }
}
```

## Git とテキストエディターでの扱い {#git}

Git の差分が小さく読みやすく保たれ、見た目の整理と挙動の変更をレビューで見分けられます。

- **1 ノード 1 行：** ノードを 1 つ変更すると、差分も 1 行だけ変わります。
- **レイアウトは別管理：** カードを動かしたときは `"layout"` だけが変わり、`"code"` は変わりません。
- **テキストエディターでの編集：** LIBERA FX でプロジェクトを閉じているあいだにテキストエディターで行を編集し、もう一度開くことができます。
- **ノードの名前の変更：** エディター上でカードの名前を変えれば `"ids"` の識別子が保たれるため、ID でそのノードを参照するゲームへの影響はありません。ただし、マテリアル、テクスチャ、モデル、パーティクルシステム、流体、Spawnable Group は、エンジンやゲームが名前で探します。これらの名前を変えると、ゲーム側にも影響します。テキストエディターで行の名前を変えると新しいノード扱いになるため、名前の変更は必ずエディターで行ってください。

## 読めない行があるとき {#closed-lines}

Carina の行に誤りがあっても、エフェクトが開けなくなったり、書いた内容が消えたりはしません。

- LIBERA FX が解釈できない行は、テキストをそのまま残し、理由付きの閉じたカードとして表示されます。
- エフェクトの残りの部分は通常どおり開けます。その行がないとグラフが成り立たない場合は、行を直すまで、外側のカードも閉じた状態になります。
- そのまま保存しても、読めない行のテキストは書き換わらずに戻ります。
- 書き出しだけが止まり、行を直すと再び書き出せます。

一方、`.lfxproj` ファイル全体が正しい JSON でない場合はファイルを開けません。その際は、問題のある行番号がメッセージに表示されます。

## Carina ではないもの {#limits}

Carina はノードグラフのテキスト表現そのものであり、それ以上の隠れた仕組みは持ちません。

- **隠れたコードはない：** Carina にあるのは配置したノードだけです。グラフに表示されないコードがテキストに隠れていることはありません。
- **命令をまとめない：** 書き出し時に複数のノードが 1 つの命令にまとめられることはありません（詳しくは[エフェクトが動くしくみ](how-effects-run.md)を参照してください）。
- **シェーダー言語ではない：** Carina はプログラムで、それを動かすのが VM です。コンバーターはコンパイラーにあたり、Carina のテキストを `.lfxp` パッケージの命令に変えます。CPU と GPU の VM は、その命令を読んで動きます。シェーダー言語は **Vela**（ヴェラ、船の帆）です。エンジンプログラマーが、GPU の VM やほかのランタイムシェーダーを書くときに使います（`.lsl` ファイル）。エフェクトを作るのに Vela は要りません。エフェクトを変えても、シェーダーのコンパイルは起きません。詳しくは[LIBERA FX Vela](shader-language.md)を参照してください。

## クイックリファレンス {#reference}

| 書き方 | 意味 |
| --- | --- |
| `name = call(argument, pin: value)` | `name` というノード。位置指定の引数とピン名指定の引数を持つ呼び出し。 |
| `name = a * b` | 四則演算ノード 1 つ（`+`・`-`・`*`・`/`）。 |
| `name = other` | 名前付きリルート。値に別の名前を付けます。 |
| `name = vector3(x, y, z)` | 3 つの値から作るベクトル（`vector2`・`vector4` も同じ）。 |
| `call(...)` | 読み取れる値を持たないノード。名前は要りません。 |
| `name.output` | 複数出力を持つノードの特定の出力（ドットを省くと最初の出力）。 |
| `name : input Scalar = 0` | 型と既定値を持つグループの入力。 |
| `output name = value` | 値を外へ出すグループの出力。 |
| `on name { ... }` | イベント `name` が起きたときに上から順に実行する処理。 |
| `` `a name with spaces` `` | スペースを含む名前。 |
| `x: @` | カーブやテーブルを `"data"` に置いているピン。 |

この表は構文の形だけをまとめたもので、すべてのノード呼び出しの一覧ではありません。各ノードの呼び出し名は、保存した `.lfxproj` ファイルで確認できます。
