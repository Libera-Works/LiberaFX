---
title: ゲームタグと時間
---

[トップ](index.md) · [ゲーム I/O](game-io.md) · [SDK・ランタイムの詳細](engine-integration.md)

# ゲームタグと時間

> **対象：** エフェクトアーティスト（Game Tags カード）＆ ゲームプログラマー（タグでエフェクトを操作する、時間の取り方を選ぶ）向け。

ゲームは自分のルールでエフェクトを分けています。戦闘のエフェクト、フィールドのエフェクト、カットシーン中に出すエフェクトなどです。戦闘が終われば戦闘のエフェクトは消し、カットシーン中は動かし続けるものと待たせるものがあります。ゲームタグを使うと、専用のエフェクト管理を書かずにこれができます。エフェクトにタグを付け、そのタグを持つエフェクトをまとめて隠す・止める・表示する・終了する・探すことができます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## ゲームタグとエフェクトタグは別物

エフェクトには 2 種類のタグがあり、混ざることはありません。

- **エフェクトタグ**（Field・World Field のタグ）は、エフェクト空間の中のエフェクトデザイナーのルールです。[Field](fields.md) を参照してください。
- **ゲームタグ**はチームのゲームのルールです。Field には関わらず、エフェクトタグがゲームタグの操作に反応することもありません。

## エフェクトにタグを付ける

- **アセットに付ける：** エフェクトのルートを選び、**Game Tags** カードにカンマか改行で区切って入力します（例：`Battle.Enemy, Cutscene.Keep`）。タグは自由入力で、選ぶための一覧はありません。プロジェクトの wiki から名前をコピーしてください。ゲーム側ではタグが enum でも、文字列のハッシュでも、Gameplay Tag でもかまいません。
- **再生を始めるときに付ける：** コンポーネントやノードでタグを足せます（Unity：`LiberaFxEffect` の **Game Tags**、Unreal：Libera Effect コンポーネントの **Game Tags**、Godot：`LiberaFxEffect` の `game_tags`）。

エフェクトのタグは両方を合わせたものです。最大 64 個、1 つ 1〜255 バイトで、重複は 1 つに数えます。ゲームが使わないタグは単に無視されます。

**階層：** クエリのタグ `Battle` は `Battle` にも `Battle.Enemy` にも一致します。`Battle.Enemy` は `Battle` には一致しません。

## タグでエフェクトを操作する

クエリはタグを並べ、そのどれか（**any**、指定すればすべて＝**all**）を持つエフェクトに一致します。**除外**するタグも指定できます。タグなしは再生中のすべてのエフェクトに一致します。一時停止中のエフェクトにも一致します。Hide と Show はすぐに見た目に反映され、エフェクトは一時停止のままです。Stop の Signal を受け取った場合は、再開したときに処理します。

| 操作 | 結果 |
|---|---|
| Hide | 何も描きません。シミュレーションは続くので、再表示したときに正しい状態です。 |
| Hide and freeze | 隠したうえで、エフェクトの時間も止めます。 |
| Show | どちらも元に戻します。 |
| Stop（Signal 名） | 下を参照。 |
| Find | 一致するエフェクトを返します。扱いはゲーム側で決められます。 |

### Signal 名付きの Stop

Stop には Signal 名を渡せます（省略可）。

- **空の名前：** すぐに終了し、リソース（GPU バッファも）を解放します。
- **エフェクトにその名前の入力 Signal がある：** その Signal を 1 回だけ受け取り、デザイナーが決めた終わり方（フェードアウト、最後の一発など）で自分で終わります。同じ名前でもう一度 Stop しても何も起きません。空の名前で Stop するとすぐに終了します。
- **エフェクトがその名前を受け付けない：** すぐに終了します。

デザイナーが気にしない場合は Signal を置かなくても、ゲームの Stop はそのまま効きます。

### 呼び出し方

**Unity（C#）**

```csharp
LiberaFxGameTags.Hide(new[] { "Battle" });
LiberaFxGameTags.HideAndFreeze(new[] { "Battle.Enemy" });
LiberaFxGameTags.Show(new[] { "Battle" });
var result = LiberaFxGameTags.Stop(new[] { "Battle" }, "BattleEnd"); // matched, killed, signalled
var effects = LiberaFxGameTags.Find(new[] { "Field" }, matchAll: false, exclude: new[] { "Field.Keep" });
```

**Unreal Engine（Blueprint・C++）：** `ULiberaGameTagsLibrary` の `HideEffectsByGameTags`、`HideAndFreezeEffectsByGameTags`、`ShowEffectsByGameTags`、`StopEffectsByGameTags`（Matched・Killed・Signalled を返します）、`FindEffectsByGameTags`。どれも Tags・Match All・Exclude を取ります。

**Godot（GDScript）**

```gdscript
LiberaGameTags.hide(["Battle"])
LiberaGameTags.hide_and_freeze(["Battle.Enemy"])
LiberaGameTags.show(["Battle"])
var result := LiberaGameTags.stop(["Battle"], "BattleEnd") # {matched, killed, signalled}
var players := LiberaGameTags.find(["Field"], false, ["Field.Keep"])
```

**独自エンジン（C ABI）：** `libera_spawnable_host_pool_acquire_with_options` で作成時のタグを渡します。`libera_effect_world_apply_game_tags` と `libera_effect_world_find_by_game_tags` は共有エフェクトワールドが進めたインスタンスに、`libera_spawnable_host_matches_game_tags` と `libera_spawnable_host_apply_game_tag_operation` は 1 つのインスタンスに働きます（`GameIo.h` を参照）。

## ポーズ中の時間

LIBERA FX は、エンジンから渡された時間だけ各エフェクトを進めます。どの時間を使うかはコンポーネントやノードの設定で、各エンジンの言葉どおりです。

| エンジン | 設定 | 動き |
|---|---|---|
| Unity | **Use Unscaled Time** | オフ：`Time.deltaTime`（`Time.timeScale` が 0 の間は止まります）。オン：`Time.unscaledDeltaTime`（ゲームのポーズ中も動きます）。 |
| Godot | ノードの **Process Mode** と **Ignore Time Scale** | Process Mode で、ツリーのポーズ中に動くかを決めます（Pausable / When Paused / Always）。Ignore Time Scale をオンにすると、`Engine.time_scale` がかかった値ではなく実時間で進みます。 |
| Unreal Engine | **Tick Even When Paused**（Component Tick）と **Use Real Time** | オフ：ゲームのデルタ（Global Time Dilation × オーナーの Custom Time Dilation）。Use Real Time：ワールドの実時間のデルタで、ゲームのポーズ中も動き続けます。再生中に切り替えても効きます。C++ では `SetUseRealTime` を使います。オフのときは、Tick Even When Paused をオンにすればゲームのデルタでポーズ中も動きます。 |

ポーズ中のエフェクトは最後の絵を描き続けます。共有エフェクトワールドは常に動くので、止まっているエフェクトと動いているエフェクトが同じワールドにいてもかまいません。

## エディターと MCP

- Game Tags カードはエフェクトのルートのインスペクターにあります。変更は元に戻す 1 回分で、`.lfxproj` に保存されます。
- MCP：`libera_game_tags` でタグを読むか設定します（空文字で消します）。[MCP ガイド](mcp-guide.md)を参照してください。
