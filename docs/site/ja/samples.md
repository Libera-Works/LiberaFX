---
title: サンプル一覧
---

# サンプル一覧

エディターに付いているエフェクトです。作りたいものに近いサンプルを開いて、変えてみてください。

**ウィンドウ → ローカルプロジェクト** に全部並んでいます。ダブルクリックすると開きます（**ファイル → 開く** なら、エディターと同じ場所の `Assets/Samples` にあります）。Effect Graph にあるメモ **Sample guide** に、作り方が書いてあります。AI クライアントは、[`libera_create_particle_sample`](mcp-guide.md) で、サンプルを今のグラフに入れられます。

サンプルの下には、粒を **CPU** と **GPU** のどちらで動かすかと、説明のあるページを書いています。絵は Godot で撮りました。ほかのエンジンでは、同じエフェクトを、そのエンジンの光とマテリアルで描きます。

<!-- samples:begin -->
## 炎と煙 {#fire}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![ReferenceFire](../images/samples/ReferenceFire.jpg){: loading="lazy"}

ReferenceFire
{: .doc-card-title}

炎、煙、火の粉を 3 つの層で重ねます。「最初の火を作る」のページで作るエフェクトです。  
CPU · [最初の火を作る](first-fire.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceToonFlame](../images/samples/ReferenceToonFlame.jpg){: loading="lazy"}

ReferenceToonFlame
{: .doc-card-title}

ふちが硬く、色を平らに塗った炎。Masked の Procedural Material で描きます。  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceMagicFire](../images/samples/ReferenceMagicFire.jpg){: loading="lazy"}

ReferenceMagicFire
{: .doc-card-title}

カメラの露出に合わせて変わるたき火と、明るさが変わらない魔法の炎。Exposure Compensation の違いが分かります。  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceSmoke](../images/samples/ReferenceSmoke.jpg){: loading="lazy"}

ReferenceSmoke
{: .doc-card-title}

上りながら広がり、うすくなる煙。自分の煙を作るときの土台です。  
CPU · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceExplosion](../images/samples/ReferenceExplosion.jpg){: loading="lazy"}

ReferenceExplosion
{: .doc-card-title}

閃光、火の玉、火花、煙、地面の焦げ跡を、時間をずらして出します。  
CPU · [Draw Order](draw-order.md) · [Decal](decal-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceMuzzleFlash](../images/samples/ReferenceMuzzleFlash.jpg){: loading="lazy"}

ReferenceMuzzleFlash
{: .doc-card-title}

銃口の光。0.1 秒で終わり、少しだけ煙が残ります。  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceLandingDust](../images/samples/ReferenceLandingDust.jpg){: loading="lazy"}

ReferenceLandingDust
{: .doc-card-title}

着地した場所から、地面の上を広がる土ぼこりの輪。  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DarkFlame](../images/samples/DarkFlame.jpg){: loading="lazy"}

DarkFlame
{: .doc-card-title}

闇の炎。Noise、Displace、Color Ramp で作った Procedural Texture で描きます。  
CPU · [ノードで炎を描く](flame-picture.md) · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ToonFlame](../images/samples/ToonFlame.jpg){: loading="lazy"}

ToonFlame
{: .doc-card-title}

DarkFlame と同じ炎を、はっきりした数段の色で塗ります。  
CPU · [ノードで炎を描く](flame-picture.md) · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SimpleFlame](../images/samples/SimpleFlame.jpg){: loading="lazy"}

SimpleFlame
{: .doc-card-title}

ほんの数ノードの炎。1 枚の絵が火になる仕組みが分かります。  
CPU · [光の玉から炎を作る](simple-flame.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CandleFlame](../images/samples/CandleFlame.jpg){: loading="lazy"}

CandleFlame
{: .doc-card-title}

ろうそくの小さな炎。絵の中のノイズが上へ流れて、ゆらめきます。  
CPU · [光の玉から炎を作る](simple-flame.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FlameInWind](../images/samples/FlameInWind.jpg){: loading="lazy"}

FlameInWind
{: .doc-card-title}

突風で横へなびく炎と煙。Procedural Material が、Fluid 2D の空気の流れを読みます。  
CPU + GPU · [光の玉から炎を作る](simple-flame.md) · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FireBreath](../images/samples/FireBreath.jpg){: loading="lazy"}

FireBreath
{: .doc-card-title}

ゲームが Finish を呼ぶまで、吹き続ける炎の息。  
CPU · [炎のブレスと落雷を作る](breath-and-lightning.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FootstepDust](../images/samples/FootstepDust.jpg){: loading="lazy"}

FootstepDust
{: .doc-card-title}

足もとの小さな土ぼこり。アニメーションが、足をつくたびに出します。  
CPU · [アニメーションとカットシーンのエフェクト](animations-and-cutscenes.md)
{: .doc-card-desc}

</div>
</div>

## ビームと軌跡 {#beams}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![ReferenceBeam](../images/samples/ReferenceBeam.jpg){: loading="lazy"}

ReferenceBeam
{: .doc-card-title}

動く 2 つの点をつなぐビーム。光が中を流れます。  
CPU · [Direct Draw](direct-draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuSplineBeam](../images/samples/CpuSplineBeam.jpg){: loading="lazy"}

CpuSplineBeam
{: .doc-card-title}

ゲームのスプラインに沿うビーム。  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceTrail](../images/samples/ReferenceTrail.jpg){: loading="lazy"}

ReferenceTrail
{: .doc-card-title}

飛ぶ光が、先細りの軌跡を引きます。  
CPU · [Ribbon](ribbon-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuGlowTrails](../images/samples/CpuGlowTrails.jpg){: loading="lazy"}

CpuGlowTrails
{: .doc-card-title}

速さが変わっても同じ長さの、光る軌跡。Trail Max Length を使います。  
CPU · [Ribbon](ribbon-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuTrailLights](../images/samples/CpuTrailLights.jpg){: loading="lazy"}

CpuTrailLights
{: .doc-card-title}

飛ぶ火花が床を照らします。Light Renderer を使います。  
CPU · [Light](light-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ProceduralSlash](../images/samples/ProceduralSlash.jpg){: loading="lazy"}

ProceduralSlash
{: .doc-card-title}

剣のひと振りの光が、弧に沿って走ります。  
粒子なし · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![LightningStrike](../images/samples/LightningStrike.jpg){: loading="lazy"}

LightningStrike
{: .doc-card-title}

本物らしい雷が 1 回落ちて、ひとりでに終わります。  
CPU · [炎のブレスと落雷を作る](breath-and-lightning.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![LightningStrikeToon](../images/samples/LightningStrikeToon.jpg){: loading="lazy"}

LightningStrikeToon
{: .doc-card-title}

絵のように描いた雷。紫で、やわらかく光ります。  
CPU · [炎のブレスと落雷を作る](breath-and-lightning.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![LightningStrikeInk](../images/samples/LightningStrikeInk.jpg){: loading="lazy"}

LightningStrikeInk
{: .doc-card-title}

絵のように描いた雷の水色版。濃い線でふちどります。  
CPU · [炎のブレスと落雷を作る](breath-and-lightning.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SwordTrail](../images/samples/SwordTrail.jpg){: loading="lazy"}

SwordTrail
{: .doc-card-title}

アニメーションの剣の両端に付ける軌跡。剣の動きがないと、火花だけが見えます。  
CPU · [アニメーションとカットシーンのエフェクト](animations-and-cutscenes.md)
{: .doc-card-desc}

</div>
</div>

## ヒット {#hits}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![HitMarkBasic](../images/samples/HitMarkBasic.jpg){: loading="lazy"}

HitMarkBasic
{: .doc-card-title}

0.2 秒のヒット。芯と光で始まり、0.05 秒でいちばん大きく、そのあと真ん中が抜けます。  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![HitMarkCritical](../images/samples/HitMarkCritical.jpg){: loading="lazy"}

HitMarkCritical
{: .doc-card-title}

同じ時間割りの会心の一撃。欠けた輪と長い十字が付きます。  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![HitMarkFire](../images/samples/HitMarkFire.jpg){: loading="lazy"}

HitMarkFire
{: .doc-card-title}

ちぎれた炎と黒い煙の、火のヒット。  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![HitShield](../images/samples/HitShield.jpg){: loading="lazy"}

HitShield
{: .doc-card-title}

六角形のドーム。Signal の ShieldHit で、当たった所から光の波が広がります。  
粒子なし · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ElementHits](../images/samples/ElementHits.jpg){: loading="lazy"}

ElementHits
{: .doc-card-title}

再生し続ける 1 つのエフェクトから、火、氷、雷のヒットを出します。ゲームは 1 回ごとに Signal を送ります。  
CPU · [エフェクトを増やさずに出す](emit-without-new-effects.md) · [Graph Group と Spawnable Group](groups.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![HitFlash](../images/samples/HitFlash.jpg){: loading="lazy"}

HitFlash
{: .doc-card-title}

画面全体が光り、ぼけ、すみが暗くなります。Post Process を使います。  
CPU · [SDK・ランタイムの詳細](engine-integration.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![BlastField](../images/samples/BlastField.jpg){: loading="lazy"}

BlastField
{: .doc-card-title}

あちこちで起こる大小の爆発。放射ブラーの大きさは、爆発ごとに違います。  
CPU · [概要](draw.md) · [SDK・ランタイムの詳細](engine-integration.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ProceduralEnergyBall](../images/samples/ProceduralEnergyBall.jpg){: loading="lazy"}

ProceduralEnergyBall
{: .doc-card-title}

ふちだけが光るエネルギーの玉。Fresnel を使います。  
粒子なし · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ProceduralShockwave](../images/samples/ProceduralShockwave.jpg){: loading="lazy"}

ProceduralShockwave
{: .doc-card-title}

地面の上を広がって消える輪。  
粒子なし · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DistortionShockwave](../images/samples/DistortionShockwave.jpg){: loading="lazy"}

DistortionShockwave
{: .doc-card-title}

空気がゆがむ輪。後ろの景色が曲がって見えます。  
CPU · [Render Target](render-targets.md)
{: .doc-card-desc}

</div>
</div>

## 天気とカメラ {#weather}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![CpuCollideRain](../images/samples/CpuCollideRain.jpg){: loading="lazy"}

CpuCollideRain
{: .doc-card-title}

屋根に当たり、流れ落ち、しぶきを上げる雨。  
CPU · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![WeatherRain](../images/samples/WeatherRain.jpg){: loading="lazy"}

WeatherRain
{: .doc-card-title}

3 つの奥行きで降る夜の雨。地面に当たると波紋としぶきが出て、上にもやが漂います。  
CPU · [時間と決定性](time-and-determinism.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![WeatherSnow](../images/samples/WeatherSnow.jpg){: loading="lazy"}

WeatherSnow
{: .doc-card-title}

風に揺れながら降り、白い地面に積もって溶ける雪。手前の雪は、ひとつずつ形の違う六角形の結晶です。  
CPU · [時間と決定性](time-and-determinism.md) · [概要](procedural.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SnowCrystals](../images/samples/SnowCrystals.jpg){: loading="lazy"}

SnowCrystals
{: .doc-card-title}

沈みながら育っていく雪の結晶。グループ「Snow Crystal」が、書き出しのときに 9 個の結晶を計算します。  
CPU · [概要](procedural.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuSnowGlobe](../images/samples/CpuSnowGlobe.jpg){: loading="lazy"}

CpuSnowGlobe
{: .doc-card-title}

ゆらして遊ぶスノードーム。プレゼントから恐竜が飛び出して子どもがおどろき、サンタは煙突からすべり落ちています。Signal で雪が舞い上がります。  
CPU · [World Field](fields.md) · [Vertex Animation](vertex-animation.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![WeatherClouds](../images/samples/WeatherClouds.jpg){: loading="lazy"}

WeatherClouds
{: .doc-card-title}

スプライト 3 枚の白い雲。形と光は、1 回だけ描く絵です。  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![WeatherCloudsOpen](../images/samples/WeatherCloudsOpen.jpg){: loading="lazy"}

WeatherCloudsOpen
{: .doc-card-title}

後ろの光のまわりから、暗い雲が開きます。穴が雲を押しのけながら広がります。  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CameraRainVolume](../images/samples/CameraRainVolume.jpg){: loading="lazy"}

CameraRainVolume
{: .doc-card-title}

カメラを囲む箱の中の雨。外へ出た粒は、反対側から戻ります。  
CPU · [ゲーム I/O](game-io.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CameraSnowFollow](../images/samples/CameraSnowFollow.jpg){: loading="lazy"}

CameraSnowFollow
{: .doc-card-title}

カメラについてくる雪。カメラが飛んでも、正しく降り続けます。  
CPU · [ゲーム I/O](game-io.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CameraDustAhead](../images/samples/CameraDustAhead.jpg){: loading="lazy"}

CameraDustAhead
{: .doc-card-title}

カメラが向いた先に漂う、細かいちり。  
CPU · [ゲーム I/O](game-io.md)
{: .doc-card-desc}

</div>
</div>

## 火花・魔法・そのほか {#magic}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![CpuWaterMagic](../images/samples/CpuWaterMagic.jpg){: loading="lazy"}

CpuWaterMagic
{: .doc-card-title}

水が集まって回り、はじけてしずくになります。メタボールどうしが溶け合います。  
CPU · [概要](draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuToonSmoke](../images/samples/CpuToonSmoke.jpg){: loading="lazy"}

CpuToonSmoke
{: .doc-card-title}

アニメ調の爆発の煙。でこぼこのモデルを、絵のような色で塗ります。1 つの設定で、軽いほこりから重い煙まで変わります。  
CPU · [概要](draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuFountain](../images/samples/CpuFountain.jpg){: loading="lazy"}

CpuFountain
{: .doc-card-title}

最初に開くサンプル。粒が生まれ、上がり、落ちて、消えます。  
CPU · [最初の噴水を作る](first-fountain.md) · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuRadial](../images/samples/CpuRadial.jpg){: loading="lazy"}

CpuRadial
{: .doc-card-title}

全方向への 1 回だけのバースト。終わると、エフェクトもひとりでに終わります。  
CPU · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceSparks](../images/samples/ReferenceSparks.jpg){: loading="lazy"}

ReferenceSparks
{: .doc-card-title}

飛び散って落ちる火花。細い線を引きます。  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuCollideSparks](../images/samples/CpuCollideSparks.jpg){: loading="lazy"}

CpuCollideSparks
{: .doc-card-title}

床と箱に当たって、はね返る火花。  
CPU · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![Fireworks](../images/samples/Fireworks.jpg){: loading="lazy"}

Fireworks
{: .doc-card-title}

時間をずらして 2 発の花火が上がり、終わった所で開きます。Sequence、Delay、Spawnable Group を使います。  
CPU · [花火サンプル](fireworks.md) · [Graph Group と Spawnable Group](groups.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuOneByOne](../images/samples/CpuOneByOne.jpg){: loading="lazy"}

CpuOneByOne
{: .doc-card-title}

粒が 1 つずつ順番に動きます。モジュール One by One を使います。  
CPU · [ひとつずつ順番に動かす](one-by-one.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuDroneShowBreak](../images/samples/CpuDroneShowBreak.jpg){: loading="lazy"}

CpuDroneShowBreak
{: .doc-card-title}

消えない光が、形から形へ飛びます。近づくものをよけ、当たった光は落ちます。  
CPU · [Goal](particle-goals.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceSplash](../images/samples/ReferenceSplash.jpg){: loading="lazy"}

ReferenceSplash
{: .doc-card-title}

物が水に落ちた所の、しずく、霧、波の輪。  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceAura](../images/samples/ReferenceAura.jpg){: loading="lazy"}

ReferenceAura
{: .doc-card-title}

足もとの輪と、キャラクターのまわりに立ちのぼる光。  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceMagicCircle](../images/samples/ReferenceMagicCircle.jpg){: loading="lazy"}

ReferenceMagicCircle
{: .doc-card-title}

地面に描く魔法陣。回る輪と、その下のやわらかい光、上がる光の粒。  
CPU · [Direct Draw](direct-draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SparkPortal](../images/samples/SparkPortal.jpg){: loading="lazy"}

SparkPortal
{: .doc-card-title}

火花でできたポータル。やわらかく曲がる火の輪が開き、向こうに別の場所が見えます。  
CPU + GPU · [GPU Particle](gpu-particles.md) · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectTornado](../images/samples/DirectTornado.jpg){: loading="lazy"}

DirectTornado
{: .doc-card-title}

粒子を使わない竜巻。Sweep で作ったモデルが回ります。  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectVine](../images/samples/DirectVine.jpg){: loading="lazy"}

DirectVine
{: .doc-card-title}

伸びていくつると、あとから開く葉。  
粒子なし · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectDomeBurst](../images/samples/DirectDomeBurst.jpg){: loading="lazy"}

DirectDomeBurst
{: .doc-card-title}

地面からせり上がるドームと、まわりに広がる波。どちらも、輪郭を Revolve で回したモデルです。  
粒子なし · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectPetals](../images/samples/DirectPetals.jpg){: loading="lazy"}

DirectPetals
{: .doc-card-title}

玉の上に咲く花。全部で 1 つのモデルです。Merge と Copy to Points を使います。  
粒子なし · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SolarSystem](../images/samples/SolarSystem.jpg){: loading="lazy"}

SolarSystem
{: .doc-card-title}

太陽を回る惑星と、惑星を回る月。親を持つ Transform を使います。  
粒子なし · [Direct Draw](direct-draw.md)
{: .doc-card-desc}

</div>
</div>

## 点・文字・布 {#points}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![CpuLogoMorph](../images/samples/CpuLogoMorph.jpg){: loading="lazy"}

CpuLogoMorph
{: .doc-card-title}

絵が粒に分かれ、別の絵になります。  
CPU · [Goal](particle-goals.md) · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuTextBurst](../images/samples/CpuTextBurst.jpg){: loading="lazy"}

CpuTextBurst
{: .doc-card-title}

粒が集まって文字になり、1 文字ずつはじけます。  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuTextReveal](../images/samples/CpuTextReveal.jpg){: loading="lazy"}

CpuTextReveal
{: .doc-card-title}

文字が順番に立ち上がり、ちりになって流れ、また戻ります。  
CPU · [ひとつずつ順番に動かす](one-by-one.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointSetFireworks](../images/samples/CpuPointSetFireworks.jpg){: loading="lazy"}

CpuPointSetFireworks
{: .doc-card-title}

星の形に開く花火。ロケットが消えた所から、火花が生まれます。  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointSetTopology](../images/samples/CpuPointSetTopology.jpg){: loading="lazy"}

CpuPointSetTopology
{: .doc-card-title}

点を線で結んだ、球と輪。  
CPU · [Topology Graph](particle-topology.md) · [概要](topology.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuScanDome](../images/samples/CpuScanDome.jpg){: loading="lazy"}

CpuScanDome
{: .doc-card-title}

点と線のドームがプレイヤーのまわりに開き、ゆれて、消えます。  
CPU · [Topology Graph](particle-topology.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectRubberBand](../images/samples/DirectRubberBand.jpg){: loading="lazy"}

DirectRubberBand
{: .doc-card-title}

粒子を使わない、たれてゆれる帯。Constrain Points を使います。  
粒子なし · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuConstraintRope](../images/samples/CpuConstraintRope.jpg){: loading="lazy"}

CpuConstraintRope
{: .doc-card-title}

先に玉の付いた、ゆれるロープ。Constraint Solver を使います。  
CPU · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuConstraintCloth](../images/samples/CpuConstraintCloth.jpg){: loading="lazy"}

CpuConstraintCloth
{: .doc-card-title}

上の端を留めた布が、はためきます。  
CPU · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuConstraintClothOnBall](../images/samples/CpuConstraintClothOnBall.jpg){: loading="lazy"}

CpuConstraintClothOnBall
{: .doc-card-title}

球の上に落ちて、かぶさる布。  
CPU · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointFile](../images/samples/CpuPointFile.jpg){: loading="lazy"}

CpuPointFile
{: .doc-card-title}

PLY ファイルの点で描く貝がら。  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuButterflies](../images/samples/CpuButterflies.jpg){: loading="lazy"}

CpuButterflies
{: .doc-card-title}

羽ばたくチョウの群れ。Vertex Animation を使います。  
CPU · [Vertex Animation](vertex-animation.md)
{: .doc-card-desc}

</div>
</div>

## Field {#fields}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![FieldExplosion](../images/samples/FieldExplosion.jpg){: loading="lazy"}

FieldExplosion
{: .doc-card-title}

火の粉が吸い込まれ、広がる爆風に吹き飛ばされます。ほかのエフェクトとゲームの物も押します。  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldNoiseSphere](../images/samples/FieldNoiseSphere.jpg){: loading="lazy"}

FieldNoiseSphere
{: .doc-card-title}

球の中だけで、Curl Noise が粒をかき回します。  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldParentExplosion](../images/samples/FieldParentExplosion.jpg){: loading="lazy"}

FieldParentExplosion
{: .doc-card-title}

親の爆発が、Spawnable Group のちりを押し流します。  
CPU · [Local Field](local-field.md) · [Quality and LOD](quality-lod.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldParticleVortex](../images/samples/FieldParticleVortex.jpg){: loading="lazy"}

FieldParticleVortex
{: .doc-card-title}

回る群れが、近くのちりを連れていきます。粒子から作る Field です。  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldPlasmaBall](../images/samples/FieldPlasmaBall.jpg){: loading="lazy"}

FieldPlasmaBall
{: .doc-card-title}

プレイヤーの手に向かって、放電が伸びるプラズマボール。  
CPU · [World Field](fields.md) · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldActorSwarm](../images/samples/FieldActorSwarm.jpg){: loading="lazy"}

FieldActorSwarm
{: .doc-card-title}

3 つの群れ。プレイヤーから逃げる、集まる、まわりを回る、の違いがあります。  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldSmokeSwirl](../images/samples/FieldSmokeSwirl.jpg){: loading="lazy"}

FieldSmokeSwirl
{: .doc-card-title}

うずに吸い込まれ、吹き払われるアニメ調の煙。4 つの Field を足します。  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldVortexPuff](../images/samples/FieldVortexPuff.jpg){: loading="lazy"}

FieldVortexPuff
{: .doc-card-title}

ひと吹きの煙が、輪になって飛んでいきます。空気をシミュレーションする Field です。  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldFluidCarry](../images/samples/FieldFluidCarry.jpg){: loading="lazy"}

FieldFluidCarry
{: .doc-card-title}

上る煙が、CPU の粒を運びます。  
CPU + GPU · [World Field](fields.md) · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuDriftHome](../images/samples/CpuDriftHome.jpg){: loading="lazy"}

CpuDriftHome
{: .doc-card-title}

吹き飛ばされた群れが、もとの流れへ戻ります。  
CPU · [Goal](particle-goals.md)
{: .doc-card-desc}

</div>
</div>

## 流体 {#fluids}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![FluidFire](../images/samples/FluidFire.jpg){: loading="lazy"}

FluidFire
{: .doc-card-title}

燃料が燃える Fluid 2D の炎。  
GPU · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FluidShallowWater](../images/samples/FluidShallowWater.jpg){: loading="lazy"}

FluidShallowWater
{: .doc-card-title}

水面を回る波。Shallow water のモデルです。  
GPU · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FluidSmoke](../images/samples/FluidSmoke.jpg){: loading="lazy"}

FluidSmoke
{: .doc-card-title}

Fluid 2D の煙。うずを巻き、World Field の弱い風になびきます。  
GPU · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuFluidVelocity](../images/samples/GpuFluidVelocity.jpg){: loading="lazy"}

GpuFluidVelocity
{: .doc-card-title}

流体が、GPU の粒を運びます。  
GPU · [GPU Particle](gpu-particles.md) · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
</div>

## GPU のたくさんの粒 {#gpu}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![GpuCurl100k](../images/samples/GpuCurl100k.jpg){: loading="lazy"}

GpuCurl100k
{: .doc-card-title}

Curl Noise の中を動く、10 万個の粒。  
GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuCurlTurbulence](../images/samples/GpuCurlTurbulence.jpg){: loading="lazy"}

GpuCurlTurbulence
{: .doc-card-title}

場所によって強さが変わる Curl Noise。  
GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuFireworks](../images/samples/GpuFireworks.jpg){: loading="lazy"}

GpuFireworks
{: .doc-card-title}

しだれ柳の花火。GPU のロケットが GPU の星を生み、星が軌跡を引きます。  
GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuRibbonDust](../images/samples/GpuRibbonDust.jpg){: loading="lazy"}

GpuRibbonDust
{: .doc-card-title}

リボンが 7 万個のちりの中を飛び、光らせて、連れていきます。  
CPU + GPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuRibbonSleeve](../images/samples/GpuRibbonSleeve.jpg){: loading="lazy"}

GpuRibbonSleeve
{: .doc-card-title}

同じ飛び方の、細いリボンです。まわりのちりが光のそでになってついていき、後ろでほどけます。  
CPU + GPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuPointSetBand](../images/samples/GpuPointSetBand.jpg){: loading="lazy"}

GpuPointSetBand
{: .doc-card-title}

動く帯の上に、粒が乗り続けます。  
GPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuDecalLights](../images/samples/GpuDecalLights.jpg){: loading="lazy"}

GpuDecalLights
{: .doc-card-title}

地面の上を走る光の輪。GPU で動かす Particle カードの Decal Renderer を使います。Godot の Mobile では、1 つのメッシュの床に、40 枚のうち 8 枚だけ出ます。  
GPU · [Decal](decal-renderer.md)
{: .doc-card-desc}

</div>
</div>

## 機能を 1 つ見せるサンプル {#function}

わざと飾りのない形にしています。機能の働きを 1 つずつ見るためのものです。

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![CpuRibbonFaceCamera](../images/samples/CpuRibbonFaceCamera.jpg){: loading="lazy"}

CpuRibbonFaceCamera
{: .doc-card-title}

同じ輪を 3 本のリボンで描き、目標、カメラ、地面のほうへ向けます。  
CPU · [Ribbon](ribbon-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DistortionTrailFade](../images/samples/DistortionTrailFade.jpg){: loading="lazy"}

DistortionTrailFade
{: .doc-card-title}

動く点の後ろに、空気のゆがみがしばらく残ります。プロジェクトに Render Target の設定が必要です。  
粒子なし · [Render Target](render-targets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SoundSignals](../images/samples/SoundSignals.jpg){: loading="lazy"}

SoundSignals
{: .doc-card-title}

音を鳴らす時を、Signal でゲームへ知らせる炎と火花。  
CPU · [ゲーム I/O](game-io.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![BulletHell](../images/samples/BulletHell.jpg){: loading="lazy"}

BulletHell
{: .doc-card-title}

何千もの弾を、1 つのエフェクトで描きます。弾の位置はゲームが送ります。  
CPU · [エフェクトを増やさずに出す](emit-without-new-effects.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuMeshSurface](../images/samples/CpuMeshSurface.jpg){: loading="lazy"}

CpuMeshSurface
{: .doc-card-title}

モデルの表面から生まれる粒。  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointAttributes](../images/samples/CpuPointAttributes.jpg){: loading="lazy"}

CpuPointAttributes
{: .doc-card-title}

生まれた点が持つ色と大きさを、粒が受け取ります。  
CPU · [Point Set](point-sets.md) · [概要](attribute.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointNormals](../images/samples/CpuPointNormals.jpg){: loading="lazy"}

CpuPointNormals
{: .doc-card-title}

同じ形の球が 2 つ。片方は点の Normal を書き換えてあり、火花が外ではなく、軸のまわりを回る向きへ飛びます。  
CPU · [Point Set](point-sets.md) · [概要](attribute.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuCurveSweep](../images/samples/CpuCurveSweep.jpg){: loading="lazy"}

CpuCurveSweep
{: .doc-card-title}

曲線に沿って、順番に生まれる粒。  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectPointSetRings](../images/samples/DirectPointSetRings.jpg){: loading="lazy"}

DirectPointSetRings
{: .doc-card-title}

粒子を使わず、点から描く輪。  
粒子なし · [Direct Draw](direct-draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuSharedChandelier](../images/samples/CpuSharedChandelier.jpg){: loading="lazy"}

CpuSharedChandelier
{: .doc-card-title}

シーンにある全部のシャンデリアのろうそくを、1 つのエフェクトがともします。  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectSharedChains](../images/samples/DirectSharedChains.jpg){: loading="lazy"}

DirectSharedChains
{: .doc-card-title}

シーンにある全部のシャンデリアの鎖を、1 つのエフェクトがつるして、ゆらします。  
粒子なし · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuCollideDebris](../images/samples/GpuCollideDebris.jpg){: loading="lazy"}

GpuCollideDebris
{: .doc-card-title}

床と箱に当たって、はね返る GPU の破片。  
CPU + GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuCameraSnowFollow](../images/samples/GpuCameraSnowFollow.jpg){: loading="lazy"}

GpuCameraSnowFollow
{: .doc-card-title}

CameraSnowFollow の雪を、GPU で降らせます。  
GPU · [ゲーム I/O](game-io.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuStandardModules](../images/samples/GpuStandardModules.jpg){: loading="lazy"}

GpuStandardModules
{: .doc-card-title}

GPU の粒の標準モジュールを、CPU の同じものと並べます。  
CPU + GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
</div>
<!-- samples:end -->

## 次に進む {#next-steps}

- [噴水](first-fountain.md) と [火](first-fire.md) のページでは、エフェクトを 1 つずつ順番に作ります。
- サンプルを作っている部品は、[Particle](particle.md)、[Field](field.md)、[Draw](draw.md) で説明しています。
