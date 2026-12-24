---
title: アニメーションとカットシーンのエフェクト
---

[トップ](index.md) · [ゲーム I/O](game-io.md) · [SDK・ランタイムの詳細](engine-integration.md)

# アニメーションとカットシーンのエフェクト

剣の軌跡は振りの一部分に、砂ぼこりは足が地面に着く瞬間に合わせたいものです。こうしたエフェクトは、エンジンのアニメーション機能の上に置けます。アニメーションの範囲の上に置いたエフェクトを、ここでは**クリップ**と呼びます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## クリップがすること

- 範囲の始まりで、エフェクトを最初から再生します。
- 範囲の終わりで `Finish` を呼びます。新しい放出が止まり、生きているものは自然に終わります（[Finish と Stop](signals-and-lifecycle.md#finish)）。
- アニメーションが途中で切られたときも、同じ終わり方をします。

決まりはこれだけです。終わりに別のことをしたいときは、ゲーム側で小さな関数を書きます。関数には、終わった理由と、範囲のどこまで進んだかが渡されます。

### クリップが終わった理由 {#reasons}

| 理由 | 起きたこと |
| --- | --- |
| Reached End | アニメーションが範囲の終わりまで進みました。 |
| Blending Out | アニメーションが普通に終わり、範囲の終わりより前に消えていきました。 |
| Interrupted | だれかが止めたか、別のアニメーションに代わりました。 |
| Jumped | アニメーションが範囲の外の時間へ移りました。 |
| Owner Gone | キャラクター、レベル、またはアニメーションの再生役が取り除かれました。 |
| Unknown | エンジンからは分かりません。LIBERA FX は推測しません。 |

進み具合は 0（範囲の始まり）から 1（終わり）までの数です。

### 専用サーバーの場合

クリップはサーバーでも同じように動き、描画だけをしません。エフェクトの Signal はゲームに届きます（[グラフィックスのないサーバー](engine-integration.md#no-graphics)）。サーバーでエフェクトがいらないときは、エンジン側のスイッチを使うか、そのトラックを再生しないでください。

## サンプルを試す {#sample}

どのプラグインにも、同じ小さなシーンが入っています。人形が 1 歩ごとに砂ぼこりを立てて歩き、そのあと刃の軌跡を引きながら剣を 3 回振ります。

| エンジン | 開くもの | エフェクトの場所 |
|---|---|---|
| Godot | `addons/liberafx/samples/animations/effects_in_animations.tscn` を開き、**現在のシーンを実行**を押します | 人形の **AnimationPlayer** のクリップにあるトラック。インポートスクリプト `humanoid_import.gd` が付けます。 |
| Unity | **Window > Package Manager > LIBERA FX Runtime > Samples > Import** のあと、シーン `EffectsInAnimations` を開き、**Play** を押します。**Timeline** パッケージが必要です。 | オブジェクト **Show** の Timeline にあるトラック |
| Unreal Engine | **Plugins > Libera Runtime for Unreal Content > Samples > Animations** の `L_EffectsInAnimations` を開き、**Play** を押します。先に**コンテンツブラウザ**の **Settings > Show Plugin Content** をオンにします。 | `AS_Walk` と `AS_SwordCombo` の **Effects** トラックにある通知 |

2 つのエフェクトは LIBERA FX エディターのサンプル `SwordTrail` と `FootstepDust` でもあります。作り方はエディターで開いて見てください。

人形のファイルは、Godot のサンプルでは glTF、Unity のサンプルでは FBX です。Unity は追加のパッケージなしでは glTF を読み込めないためです。クリップと時間は同じです。

`SwordTrail` を自分の武器で使うときは、刃の真ん中に置き、エフェクトの前を剣先に向けます。前は Godot では **-Z**、Unity では **+Z**、Unreal Engine では **+X** です。リボンは刃と一緒に回るので、どの向きの振りにも合います。フレームごとに刃の位置を 1 点取り、その点を通る丸い線を描きます。速い振りなら、毎秒 60 フレームで 4 から 6 フレームの範囲で足ります。

## Godot

`LiberaFxEffect` には `active` プロパティがあります（インスペクターの **Animation**）。true で最初から再生し、false で Finish します。

1. エフェクトの `autoplay` をオフにします。オンのままだと、シーンの開始時にも再生されます。
2. `AnimationPlayer` に `active` のキーを打ちます。範囲の始まりに true、終わりに false です。トラックの更新モードは **Discrete（離散）** にします。*Continuous（連続）* では、2 つのキーの中間で値が切り替わってしまいます。
3. エフェクトの `clip_player` に、その `AnimationPlayer` を指定します。

`clip_player` は、アニメーションが途中で切られたときに必要です。切られると false のキーまで届かないため、`clip_player` がないとエフェクトは続いてしまいます。指定しておくと、再生の停止、別のアニメーションへの切り替え、プレイヤーの削除のときにエフェクトが Finish します。

範囲ではなく一瞬だけのときは、**Call Method（メソッド呼び出し）** トラックから `play()` を呼びます。

知っておくと便利なこと:

- 1 つのノードが再生する範囲は一度に 1 つです。前の範囲が消えていく途中で次の範囲が始まると、エフェクトは最初からやり直します。両方見せたいときはノードを 2 つ使ってください。
- アニメーションを一時停止しても、速度を 0 にしても（ヒットストップ）、範囲は終わりません。エフェクトは動き続けます。
- `AnimationTree` は、アニメーションから離れたことを知らせません。キーは働きますが、途中で切られてもエフェクトは Finish せず、理由は Unknown になります。
- エディターでは、エフェクトはアニメーションパネルの時間の絵を表示します。時間を戻したときも同じです。`clip_player` の指定が必要です。自分で書いた関数はそこでは動きません。
- エフェクトの最初の絵は、キーの 1 フレームあとに出ます。別の `AnimationPlayer` からアニメーションを始めると、アニメーション自体も 1 フレーム遅れて始まります。毎秒 30 フレームでは、とても短い範囲の始まりが見えないことがあります。

### 終わり方を自分で決める

ノードをスクリプトで拡張します。スクリプトの中でエフェクトを終わらせたときは true を返します。それ以外は Finish されます。

```gdscript
extends LiberaFxEffect

func _clip_ending(reason: int, progress: float) -> bool:
	if reason == CLIP_END_INTERRUPTED:
		send_signal("Cancelled") # エフェクトの入力 Signal。エフェクトが自分の終わり方を見せる
		return true
	return false
```

すぐに消したいときは、ここで `stop()` を呼んで true を返します。

別のスクリプトからは、終わった後に届くシグナル `clip_ended(reason, progress)` に接続できます。

## Unity

### Timeline

プロジェクトに **Timeline** パッケージ（`com.unity.timeline`）が必要です。

1. Timeline に **Libera Effect Track** を追加し、シーンの `LiberaFxEffect` を結び付けます。
2. そのエフェクトの `Play On Enable` をオフにします。オンのままだと、シーンの開始時にも再生されます。
3. トラックにクリップを追加します。クリップの始まりと終わりが範囲になります。

| クリップの設定 | 意味 |
| --- | --- |
| **Package** | 再生するエフェクト。空のときは、結び付けたコンポーネントのもの。 |
| **Remove At Once** | クリップの終わりでエフェクトをすぐに消します。オフのときは Finish します。 |

Timeline を一時停止すると、エフェクトも一時停止します。速度を 0 にしたとき（ヒットストップ）は、クリップは終わらず、エフェクトは動き続けます。Play モードの外では、Timeline ウィンドウの時間の絵を表示します。時間を戻したときも同じです。

このトラックのクリップはフェードしないため、Timeline では理由が Blending Out になることはありません。

終わり方を自分で決めるときは、クリップのクラスを作り、同じトラックに追加します。

```csharp
using LiberaFx.Unity;
using LiberaFx.Unity.Timeline;

public sealed class CancelledClip : LiberaFxEffectClip
{
    protected override bool OnEffectEnding(LiberaFxEffect effect, LiberaFxClipEnd end)
    {
        if (end.Reason != LiberaFxClipEndReason.Interrupted) return false;
        effect.SendSignal("Cancelled"); // エフェクトの入力 Signal。エフェクトが自分の終わり方を見せる
        return true; // この関数がエフェクトを終わらせた
    }
}
```

`OnEffectStarted` は、エフェクトが始まった直後に呼ばれます。

### アニメーションイベント

アニメーションイベントからは、アニメーションするオブジェクトに付いた `LiberaFxEffect` の `Play` と `Finish` を呼べます。アニメーションが途中で切られると、範囲の終わりに置いたイベントは届きません。その可能性があるときは Timeline を使うか、自分のスクリプトから `Finish` を呼んでください。

## Unreal Engine

アニメーションシーケンスまたはモンタージュに通知（ノーティファイ）を追加します。

| 通知 | すること |
| --- | --- |
| **Libera Effect** | ある一瞬にエフェクトを再生します。エフェクトは自分で終わります。 |
| **Libera Effect (Timed)**（通知ステート） | 範囲の間エフェクトを再生し、終わりで Finish します。 |

| 設定 | 意味 |
| --- | --- |
| **Package** | エフェクト。 |
| **Socket** | 再生するボーンまたはソケット。None のときはメッシュ自身です。メッシュにないソケットのときは警告を 1 回出し、何も再生しません。 |
| **Attached** | エフェクトがソケットに付いていきます。オフのときは、始まった場所に残ります。 |
| **Location**、**Rotation**、**Scale** | ソケットからの相対的な位置・回転・大きさ。 |
| **Remove at Once at the End**（Timed のみ） | 範囲の終わりでエフェクトをすぐに消します。オフのときは Finish します。 |

アニメーションエディターでは、エフェクトはタイムラインの時間の絵を表示します。時間を手で動かしたときや、戻したときも同じです。

再生のたびに専用のコンポーネントが作られ、エフェクトが終わると取り除かれます。自分では終わらないエフェクトを **Libera Effect** で出すと残り続けるので、その場合は Timed を使ってください。

専用サーバーでも通知は再生されます。サーバーで出したくないときは、通知の **Trigger on Dedicated Server** をオフにします。

### 終わり方を自分で決める

**Libera Effect (Timed)** のブループリントを作り、**On Effect Ending** を上書きします。エフェクトと、終わりの情報が渡されます。**Reason**（理由）、**Progress**（進み具合）、**Animation**、**Montage**、同じグループの別のモンタージュが今再生中か（**Replaced**、**Replaced By**）です。たとえば **Reason** が *Interrupted* のとき、エフェクトに **Send Signal** で `Cancelled` を送って true を返し、それ以外では false を返します。

**On Effect Spawned** は、エフェクトが始まった直後に呼ばれます。ここで設定した値は、エフェクトの次のステップから効きます。通知のオブジェクトは全キャラクターで 1 つを共有しているので、値を保存するときは通知ではなくキャラクター側に置いてください。

知っておくと便利なこと:

- 範囲の途中で同じモンタージュをもう一度再生すると、前のエフェクトには Interrupted が届き、新しいエフェクトが始まります。
- セクションがループし、範囲がセクションより短いときは、周回ごとに始まって終わります。セクション全体を覆う範囲は、ループしても続きます。
- 再生速度を 0 にしても、エフェクトは動き続けます。
- モンタージュではないアニメーションからは分かることが少ないため、Unknown になることが多くなります。

### シーケンサー

1. **Libera Effect** コンポーネントを持つアクターをレベルシーケンスに追加し、コンポーネントの **Auto Play** をオフにします。オンのままだと、レベルの開始時にも再生されます。
2. アクターまたはコンポーネントで **+ Track > Libera Effect** を選びます。最初に 2 秒のセクションが 1 つ入ります。
3. セクションの両端をドラッグして範囲を決めます。**+ Section** で追加できます。

セクションの設定は、上と同じ **Remove at Once at the End** だけです。シーケンスを一時停止すると、エフェクトも一時停止します。エディタでは、シーケンサーウィンドウの時間の絵を表示します。時間を戻したときも同じです。

シーケンサーは、アニメーションの通知も再生します。1 つのセクションがアニメーションを繰り返すとき、エンジンは、アニメーションが最初に戻るフレームの通知を出しません。そこに通知がある場合（時刻 0 の足音など）は、1 回ごとに 1 つのセクションを使ってください。サンプルの歩きは、この形です。

終わり方を自分で決めるときは、**Libera Effect Section** のブループリントを作り、通知と同じように **On Effect Ending** を上書きします。作ったクラスは **+ Section** に出ます。これらの関数はゲーム中に動き、エディタで時間を動かしている間は動きません。シーケンサーで Blending Out になることはありません。アクター自体が破棄されたときは、エフェクトも一緒に消え、関数は呼ばれません。

## 次に読むページ

- [ゲーム I/O](game-io.md): ゲームとエフェクトの間の Signal と値
- [Signal とライフサイクル](signals-and-lifecycle.md): エフェクトに自分の終わり方を持たせる
- [UI と 2D ゲームのエフェクト](view-place.md)
