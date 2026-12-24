---
title: ゲームからエフェクトを操作する
---

[トップ](index.md) · [ゲーム I/O](game-io.md) · [SDK・ランタイムの詳細](engine-integration.md)

# ゲームからエフェクトを操作する

> **対象：** ゲームプログラマーと、Blueprint を使うデザイナー向け。

このページでは、ゲームの中での 1 つのエフェクトの一生を順にたどります。作る、値を渡す、再生する、やり取りする、終わらせる、片づける、の順です。例に使うのは、数値 `Power`、色 `Tint`、Signal `Hit` を持つヒットエフェクトです。これらは、エフェクトの作者が[ゲーム I/O ノード](game-io.md)に付けた名前です。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 1 つのオブジェクトが 1 つのエフェクトを再生する {#object}

| | Unity | Unreal Engine | Godot |
| --- | --- | --- | --- |
| 置くもの | コンポーネント `LiberaFxEffect` | コンポーネント **Libera Effect**（`ULiberaEffectComponent`）。パッケージをレベルへドラッグしても置けます | ノード `LiberaFxEffect` |
| コンパイル済みのエフェクト（`.lfxp`） | **Package** | **Package** | **Package** |
| 置いたらすぐ再生する | **Play On Enable** | **Auto Play** | **Autoplay** |

エフェクトはオブジェクトについて動きます。オブジェクトを動かすか、手や武器に取り付けてください（[エフェクトを所有者の位置に置く](engine-integration.md#place-the-effect-at-its-owner)）。

## ゲームの実行中に作る {#create}

エフェクトを入れたオブジェクトを、エンジンのいつもの方法で 1 度だけ用意します。プレハブ、Blueprint のアクター、シーンのどれかです。再生の前に値を渡したいときは、自動再生を **オフ** にします。あとは、必要な場所にコピーを作り、値を設定して **Play** を呼びます。

```csharp
// Unity。hitPrefab はプレハブの LiberaFxEffect。Play On Enable はオフ
var fx = Instantiate(hitPrefab, point, Quaternion.identity);
fx.SetInitialProperty("Power", 2f);
fx.SetInitialProperty("Tint", Color.cyan);
fx.Play();
```

```cpp
// Unreal。アクターのコンポーネントに取り付ける。最後の引数で Auto Play をオフにする
auto* Effect = ULiberaEffectComponent::SpawnEffectAttached(HitPackage, Mesh, TEXT("hand_r"),
    FVector::ZeroVector, FRotator::ZeroRotator, false);
Effect->SetInitialPropertyFloat(TEXT("Power"), 2.0);
Effect->SetInitialPropertyColor(TEXT("Tint"), FLinearColor(0, 1, 1));
Effect->Play();
```

```gdscript
# Godot。hit.tscn は LiberaFxEffect のシーン。Autoplay はオフ
var fx: LiberaFxEffect = preload("res://fx/hit.tscn").instantiate()
fx.set_initial_property("Power", 2.0)
fx.set_initial_property("Tint", Color.CYAN)
add_child(fx)
fx.global_position = point
fx.play()
```

**Blueprint では：** **Spawn Libera Effect Attached** を **Auto Play Effect** オフで呼び、値ごとに **Set Initial Property Float**、**Bool**、**Color**（ほかの型は **Values**）、最後に **Play** を呼びます。レベルの中の場所に出すときは、Libera Effect コンポーネントを持つ Blueprint アクターを作り、**Spawn Actor from Class** で出します。

ヒットの多いゲームでは、1 回ごとにオブジェクトを作らなくてもかまいません。[1 つのエフェクトが、たくさんの Signal に応えられます](emit-without-new-effects.md)。

## 値を渡す {#values}

入力プロパティの設定方法は 2 つあります。どちらを使うかは、いつ渡すかで決まります。

| | **Play** の前 | 再生中 |
| --- | --- | --- |
| 使うもの | **Set Initial Property**（Unreal は **Set Initial Property Float**、**Bool**、**Color**、**Values**） | **Set Property** |
| エフェクトに届くとき | 最初の瞬間から。始まりのバーストにも効きます | 次のステップから |
| 続く期間 | このオブジェクトの、これからのすべての再生 | エフェクトが止まるか、**Clear Property** を呼ぶまで |

ワールドの中の場所と変換（World Position、Matrix）には、始まりの値がありません。Play の前にオブジェクトをその場所へ置くか、場所を Signal と一緒に送ります。

```csharp
// Unity
fx.SetProperty("Power", 5f);
fx.ClearProperty("Power"); // 始まりの値に戻す
```

```cpp
// Unreal。Blueprint では Set Property Float、Clear Property
Effect->SetPropertyFloat(TEXT("Power"), 5.0);
Effect->ClearProperty(TEXT("Power"));
```

```gdscript
# Godot
fx.set_property("Power", 5.0)
fx.clear_property("Power")
```

## 出来事を伝える、知らせを受け取る {#signals}

**Signal** は「何かが起きた」という知らせです。再生中に送ってください。Play の前は、受け取る相手がまだいません。

```csharp
// Unity
fx.BindSignal("Landed", e => audioSource.Play()); // エフェクトから
fx.SendSignal("Hit", hit.point);                  // エフェクトへ。ワールドの位置と一緒に
```

```cpp
// Unreal。Blueprint では Bind Signal、Send Signal Location
FLiberaSignalHandler Handler;
Handler.BindUFunction(this, TEXT("OnLanded")); // UFUNCTION() void OnLanded(const FLiberaGameIoEvent& Event);
Effect->BindSignal(TEXT("Landed"), Handler);
Effect->SendSignalLocation(TEXT("Hit"), HitResult.ImpactPoint);
```

```gdscript
# Godot
fx.bind_signal("Landed", func(_event): $Sound.play())
fx.send_signal("Hit", hit_position)
```

Godot の `send_signal` は、エフェクトへ送る呼び出しです。Godot 自身の `emit_signal` とは別のものです。

エフェクトの答えは、呼び出しの中ではなく、エフェクトの次のフレームで届きます。すべての型の値と、すべての呼び出しは[ゲーム I/O](game-io.md#call-from-the-engine)にあります。

## 再生、一時停止、終了 {#play-and-end}

| したいこと | Unity | Unreal Engine | Godot |
| --- | --- | --- | --- |
| 始める。もう再生中なら何も起きない | `Play()` | **Play** | `play()` |
| 最初からやり直す | `Restart()` | **Restart** | `restart()` |
| 止めておき、続きから動かす | `Pause()`、`Resume()` | **Set Paused** | `paused = true`、`paused = false` |
| 遅く、または速くする | `TimeScale = 0.5` | **Set Time Scale** | `time_scale = 0.5` |
| もう出さない。今あるものは最後まで生きる | `Finish()` | **Finish** | `finish()` |
| 同じ。ただし遅くとも 2 秒後には消える | `Finish(2f)` | **Finish**、Seconds に 2 | `finish(2.0)` |
| すぐに消す | `Stop()` | **Stop** | `stop()` |
| 爆発など、エフェクトが自分の終わり方を持っている | `Stop("Explode")` | **Stop**、Signal Name に `Explode` | `stop("Explode")` |

どの終わり方を選ぶかは、[Finish と Stop](signals-and-lifecycle.md#finish)にあります。

## 終わったことを知り、片づける {#over}

エフェクトが終わっても、オブジェクトは残ります。もう一度再生できるようにするためです。1 回のヒットのために作ったコピーは、終わったあとにどうするかを **When Finished** で選びます。プレハブ、Blueprint、シーンの中でも、コードでも選べます。

| When Finished | Unity | Unreal Engine | Godot |
| --- | --- | --- | --- |
| 何もしない（始まりの設定） | **None** | **Nothing** | **Nothing** |
| 見えなくする。また使える | **Disable**：GameObject をオフにする | **Hide**。次の Play でまた見える | **Hide**。次の play でまた見える |
| 消す | **Destroy**：GameObject を消す | **Destroy**：コンポーネントを消す。Libera Effect アクターなら、アクターも消す | **Free**：ノードを消す |

Unreal でそのほかのアクターを消すときは、アクターの **Auto Destroy When Finished** をオンにするか、次のイベントの中で消します。

ゲームが知らせを受け取ることもできます。イベント **Finished** は、1 回の Play につき 1 回、エフェクトの最後の知らせとして届きます。この中で、もう一度再生しても、何を消してもかまいません。

```csharp
// Unity
fx.WhenFinished = LiberaFxWhenFinished.Destroy;
fx.Finished += reason => Debug.Log(reason); // Ended、Stopped、Failed のどれか
```

```cpp
// Unreal。Blueprint では、コンポーネントのイベント On Finished
Effect->WhenFinished = ELiberaWhenFinished::Destroy;
Effect->OnFinished.AddDynamic(this, &AHitSpot::OnHitOver); // UFUNCTION() void OnHitOver(ELiberaFinishReason Reason);
```

```gdscript
# Godot
fx.when_finished = LiberaFxEffect.WHEN_FINISHED_FREE
fx.finished.connect(func(reason: int): print(reason)) # REASON_ENDED、REASON_STOPPED、REASON_FAILED のどれか
```

| 理由 | 意味 |
| --- | --- |
| **Ended** | 自分で最後まで終わった。Finish や、Signal を付けた Stop のあとも同じです。 |
| **Stopped** | **Stop** で止めた。**Restart** も、前の再生をこの理由で終えます。 |
| **Failed** | 再生できなかった。理由はエラーのイベントに届きます。Unity は `Error`、Unreal は **On Error**、Godot は `failed` です。 |

- ずっと繰り返すエフェクトは、自分では終わりません。先に **Finish** を呼びます。
- イベントはフレームの終わりに届きます。Stop の呼び出しの中では届きません。
- 自分で消したオブジェクトや、ゲームから外したオブジェクトからは、何も届きません。
- Godot のイベントの中でエフェクト自身のノードを消すときは、`queue_free()` を使います。シグナルを送っている最中のノードに `free()` を呼ぶと、Godot が断ります。

自分で調べるときは、状態を読みます。Unity は `State`、Unreal は **Get State**、Godot は `get_state()` です。ゲームの中のすべてのエフェクトについてまとめて知りたいときは、[State Signal](game-io.md#state-signal) を受け取ります。

## たくさんのエフェクトをまとめて扱う {#many}

「カットシーンの間、戦闘のエフェクトをすべて隠す」ために、自分で一覧を持つ必要はありません。エフェクトに[ゲームタグ](game-tags.md)を付ければ、タグでまとめて隠す、止める、表示する、終了する、探すことができます。風や時刻のように、すべてのエフェクトが共有する値には[グローバルゲーム I/O](game-io.md#global-game-io)を使います。

アニメーションやカットシーンの中のエフェクトには、エンジンの[トラックや通知](animations-and-cutscenes.md)を使います。性能の低い機器でどこまで細かく出すかは、[Quality and LOD](quality-lod.md) で決めます。

## 何も起きないとき {#problems}

ほとんどの呼び出しは結果を返します。*Ok*（Godot では `0`）なら、受け付けられています。

| 結果や状態 | すること |
| --- | --- |
| *NotReady* | エフェクトがまだ再生されていません。Signal とプロパティは Play のあとに渡します。Play の前は、始まりの値を使います。 |
| *NodeNotFound* | その名前の入力がありません。大文字と小文字は区別されます。`GetGameIoPorts()`（Godot は `get_game_io_ports()`）で名前の一覧が見られます。名前を変えたあとは、エフェクトを書き出し直します。 |
| *InvalidValueType* | 値の数が合っていません。色に数値を 1 つだけ渡した場合などです。 |
| *Busy* | 別のスレッドから呼ばれました。エンジンのメインスレッドから呼びます。 |
| 状態が **Failed** | 理由はエラーのイベントと `LastError`（Godot は `failed` と `get_gpu_error()`）でわかります。 |
| 状態が **Loading** | まだ読み込まれていないものを待っています。そろえば自分で始まります。足りないライブラリの名前は `LastError` にあります。 |

## 次のステップ

- [ゲーム I/O](game-io.md)：作者が入出力を作る方法と、すべての呼び出し。
- [SDK・ランタイムの詳細](engine-integration.md#prepared-playback)：レベルの読み込み中にエフェクトを準備しておく。
- [独自エンジンへの組み込み](custom-engine.md)：同じ操作を C のインターフェースで行う。
