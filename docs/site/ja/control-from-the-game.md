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
fx.SetProperty("Power", 2f);
fx.SetProperty("Tint", Color.cyan);
fx.Play();

// プレハブなしで、パッケージから作る。場所はワールドの座標。親を渡すと、そこから親について動く
LiberaFxEffect.Spawn(dustPackage, foot.position);
var trail = LiberaFxEffect.Spawn(trailPackage, hand.position, hand.rotation, hand);
```

```cpp
// Unreal。アクターのコンポーネントに取り付ける。最後の引数で Auto Play をオフにする
auto* Effect = ULiberaEffectComponent::SpawnEffectAttached(HitPackage, Mesh, TEXT("hand_r"),
    FVector::ZeroVector, FRotator::ZeroRotator, false);
Effect->SetPropertyFloat(TEXT("Power"), 2.0);
Effect->SetPropertyColor(TEXT("Tint"), FLinearColor(0, 1, 1));
Effect->Play();

// レベルの中の場所に出す。ここでは今の足の位置。そのまま動かない
ULiberaEffectComponent::SpawnEffectAtLocation(this, DustPackage, Mesh->GetSocketLocation(TEXT("foot_l")));
```

```gdscript
# Godot。hit.tscn は LiberaFxEffect のシーン。Autoplay はオフ
var fx: LiberaFxEffect = preload("res://fx/hit.tscn").instantiate()
fx.set_property("Power", 2.0)
fx.set_property("Tint", Color.CYAN)
add_child(fx)
fx.global_position = point
fx.play()

# シーンなしで、パッケージから作る
var dust := LiberaFxEffect.new()
dust.package = preload("res://fx/dust.lfxp")
dust.position = foot_position
add_child(dust) # ここで再生が始まる。先に autoplay を false にすると始まらない
```

**Blueprint では：** **Spawn Libera Effect Attached** を **Auto Play Effect** オフで呼び、値ごとに **Set Property Float**、**Bool**、**Color**、最後に **Play** を呼びます。レベルの中の場所に出すときは、**Spawn Libera Effect at Location** を同じように使います。

**Unreal での持ち主：** **Spawn Libera Effect at Location** で出したエフェクトは、レベルのものです。作ったアクターがいなくなっても再生を続けます。アクターと一緒に終わらせたいときは **Owner Actor** を渡します。そのアクターが破棄されると、エフェクトもすぐに終わります。どちらの場合も、アクターが動いてもエフェクトはその場所に残ります。場所は、ほかの置き方と同じく [Owner Matrix](engine-integration.md#place-the-effect-at-its-owner) でエフェクトに入ります。ゲームがまだ使うかもしれないので、どちらの関数も、終わったあとのコンポーネントを消しません。もう使わないエフェクトは、**When Finished** を **Destroy** にしてください。

ヒットの多いゲームでは、1 回ごとにオブジェクトを作らなくてもかまいません。[1 つのエフェクトが、たくさんの Signal に応えられます](emit-without-new-effects.md)。

## 値を渡す {#values}

入力プロパティの値は **Set Property** で渡します。いつ呼んでもかまいません。

- **Play の前**に渡すと、エフェクトはその値で始まります。始まりのバーストにも効きます。
- **再生中**に渡すと、次のステップから効きます。

値はオブジェクトに残ります。止めてもう一度再生しても同じ値です。**Clear Property** を呼ぶと、始まりの値に戻ります。

**始まりの値**は、デザイナーが決めた値です。エフェクトの Initial value か、インスペクターや詳細パネルで[このオブジェクトだけに決めた値](game-io.md#start-values)です。

ゲームが自分でオブジェクトを使い回すときは、戻すときに **Clear Properties** を呼びます。呼ばないと、次に使う人が前の値を受け取ってしまいます。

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
| 見えなくする。また使える | **Disable**：GameObject をオフにする。次の Play でまたオンになる | **Hide**。次の Play でまた見える | **Hide**。次の play でまた見える |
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
名前や値が間違っているときは、ログにも警告が出ます（1 回の再生につき 1 回）。オブジェクト、エフェクト、呼び出しの名前と、何が違うか、エフェクトが持つ名前の一覧が書かれます。エフェクトはそのまま続き、エラーのイベントは来ません。

| 結果や状態 | すること |
| --- | --- |
| *NotReady* | エフェクトがまだ再生されていません。Signal は Play のあとに送ります。または、オブジェクトがオフのとき、シーンの外にあるときに Play が呼ばれました。戻ってから、もう一度呼びます。 |
| *NodeNotFound* | その名前の入力がありません。大文字と小文字は区別されます。`GetGameIoPorts()`（Godot は `get_game_io_ports()`）で名前の一覧が見られます。名前を変えたあとは、エフェクトを書き出し直します。 |
| *InvalidValueType* | 値の数が合っていません。色に数値を 1 つだけ渡した場合などです。 |
| *Busy* | 別のスレッドから呼ばれました。エンジンのメインスレッドから呼びます。 |
| 状態が **Failed** | 理由はエラーのイベントと `LastError`（Godot は `failed` と `get_gpu_error()`）でわかります。 |
| 状態が **Loading** | まだ読み込まれていないものを待っています。そろえば自分で始まります。足りないライブラリの名前は `LastError` にあります。 |

## 次のステップ

- [ゲーム I/O](game-io.md)：作者が入出力を作る方法と、すべての呼び出し。
- [SDK・ランタイムの詳細](engine-integration.md#prepared-playback)：レベルの読み込み中にエフェクトを準備しておく。
- [独自エンジンへの組み込み](custom-engine.md)：同じ操作を C のインターフェースで行う。
