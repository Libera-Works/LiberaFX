# What LIBERA FX wants to be (#78)

The aim behind all decisions. It is not a task list: use the questions in section 5 when something is added or changed.

日本語は[下にあります](#ja).

## 1. The problem

Real-time effects depend on one game engine today.

- The data of an effect is in a form that only this engine knows.
- When the engine changes, or a game is made again for new machines, its effects are built again from nothing.
- Models live for many years. Effects do not.
- What was learned while making an effect stays locked in one place.

## 2. The idea

LIBERA FX is a tool of its own for making effects, as there are tools for modelling. **An effect is an asset that belongs to its maker, not to an engine.**

On purpose it has

- no rendering engine of its own,
- no renderer of its own for the preview,
- no management of resources that belong to an engine.

It keeps the data; the engine draws. These are not missing features. They are what keeps an effect independent.

## 3. What belongs to it

| Area | Examples |
|---|---|
| Making | node graphs, Inspector, undo and redo, saving and loading |
| Simulation | CPU and GPU particles, 2D and 3D fluids, flow maps, nested effects |
| Procedural work | models, textures, materials, attributes and how they connect |
| Assets without an engine | portable identity, independent data, a converter for each engine |
| Quality | repeatable results, control of time, messages that help, the same result in every engine |

## 4. In which order

The number of features is no aim. But cutting features only to have fewer must not take away what the tool is for, and not everything has to be finished at once.

1. **The base:** editing, saving, reusing and keeping data can be trusted.
2. **The power to make effects:** particles, fluids, flow maps and procedural work together. A 3D fluid that moves GPU particles is a central part of this, not an extra.
3. **Use in several engines:** the same asset is used again and runs well in each.

## 5. Questions for every new feature

- Can an effect artist make more with it?
- Does it tie us more to one engine?
- Can the asset still be used in many years?
- Does it combine with the other features?
- Does the same data work in several engines?
- Does it fit a tool without its own renderer and without its own management of resources?

<a id="ja"></a>

## 日本語

LIBERA FX は、エフェクトを作るための独立したツールです。**エフェクトは、エンジンのものではなく、作った人の資産です。**

- **解決したいこと：** 今のエフェクトは、1 つのゲームエンジンに縛られています。エンジンが変わったり、作り直したりするたびに、最初から作ることになります。モデルのように長く使えません。
- **わざと持たないもの：** 自前の描画エンジン、自前のプレビュー用レンダラー、エンジンのリソース管理。足りないのではなく、エンジンに縛られないためです。
- **作る順番：** ① 編集・保存・再利用が信頼できること ② 粒子、流体、Flow Map、プロシージャルを組み合わせて作れること（3D の流体で GPU の粒子を動かすことは、その中心です）③ 複数のエンジンで同じ資産が使えること。
- **機能を減らすこと自体は目標にしません。** 全部を同時に完成させることも目標にしません。

新しい機能を考えるときの問い：

- エフェクトを作る人の力になるか
- 1 つのエンジンへの依存を増やさないか
- 長く使える資産のままか
- ほかの機能と組み合わせられるか
- 同じデータが複数のエンジンで使えるか
- 自前のレンダラーやリソース管理を持たない考え方に合うか
