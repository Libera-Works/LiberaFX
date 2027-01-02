---
title: Lines that branch
---

# Lines that branch: lightning, roots, cracks, leaves

> **For:** effect artists who want shapes that differ each time, without drawing them. You make one bolt of lightning in about ten minutes; roots, trees, cracks and veins are the same steps with other numbers.

[Home](index.md) · [Point Sets](point-sets.md) · [Sweep](procedural-resources.md#sweep) · [Lightning with pictures](breath-and-lightning.md)

The card **Branches** of the Attribute Graph puts smaller lines on a line, and smaller ones on these. It only makes lines. What you see is up to you: a skin with a **Sweep**, a picture with **Distance to Lines**, or particles.

![Six shapes of thin lines: a bolt of lightning, a tree, a leaf, cracks, roots and frost](images/branches.png)

*The lines that the card makes, drawn with their Width. From the left: lightning, a tree, a leaf, cracks, roots, frost. The settings are [in the table below](#others).*

## A bolt of lightning {#lightning}

**1. The lines.** In the Attribute Graph:

1. Add a **Procedural Spline** with two knots: (0, 9, 0) in the sky and (0, 0, 0) on the ground. The lines grow from the first knot.
2. Connect it to a **Branches** card, and this to a Point Set Output with the name `Bolt`.
3. Set **Branches on each line** 5, **From** 0.1, **To** 0.9, **Length** 0.45, **Width** 0.5, **Kinks** 15, **Kink size** 0.1, **Random** 0.6 and **Variants** 4.

**Variants** makes four different bolts in the one Point Set. Look at them in the viewer of the card.

**2. The skin.** Add a Procedural Model that [starts with a Sweep](procedural-resources.md#sweep):

1. **Path**: Spline (Point Set), `Bolt`. **Segments** 4, **Sides** 5. Each kink gets a ring of its own, so a few segments are enough.
2. Show **Radius** and **End** as pins of the model.

**3. Thickness and growth.** Beside the model add four **Read Point Attribute** cards: `Width`, `Begin`, `Span` and `Variant`. Leave their **Location** empty. Then write two formulas on the pins:

| Pin | Formula |
| --- | --- |
| Radius | `Width * 0.04` |
| End | `(time() * 8 - Begin) / Span - abs(Variant - randomInt(min: 0, max: 3)) * 1000` |

- `Width * 0.04`: the trunk has a radius of 4 cm, its branches 2 cm, theirs 1 cm.
- `time() * 8`: the bolt reaches its farthest tip in an eighth of a second. A branch starts when the bolt is there.
- The last part hides the bolts that are not chosen: their End is far below 0.

**4. Another one each time.** Click the empty space of the Effect Graph, turn **Use Seed** off and set **Random from** to **Shared (game)** ([seeds](time-and-determinism.md#seeds)). Each play then takes one of the four.

**5. Light.** Give the model a Procedural Material with **Blend Mode** Additive, and a colour with its largest channel above 1. For a soft light around it, add a second model with the same path and formulas but a radius of `Width * 0.2`, and multiply its colour by a [Fresnel](procedural-resources.md#fresnel) with **Glow** on **Middle**.

Before you use quick flashes that fill the screen, read [Quick flashes and players](breath-and-lightning.md#steady-light).

## What each line knows {#attributes}

All of a line has the same values. Read them with **Read Point Attribute**.

| Attribute | Value |
| --- | --- |
| `Level` | 0 for a line that you gave, 1 for its branches, 2 for theirs |
| `Width` | 1 for a line that you gave, and smaller at each level by the setting **Width** |
| `Begin` | Where the line starts, on the way from the root to the farthest tip: 0 to 1 |
| `Span` | How much of this way the line covers |
| `Variant` | Which of the **Variants** it belongs to, from 0 |
| `Random` | 0 to 1, another number for each line |

For growth, let a number go from 0 to 1 and write `(Grow - Begin) / Span` on **End**. To let it vanish from the root, write the same on **Start** a little later.

The lines also keep what the source gave them: branches on a **Text** know their `Letter`.

## The others {#others}

Set a number to what the table says and leave the rest.

| To get | Source | Branches | Then |
| --- | --- | --- | --- |
| **Tree** | A spline from the ground up | Levels 3, Branches 6, From 0.3, To 1, Angle 45, Around the line **A turn further each**, Length by place from 1.3 to 0.3, Width 0.5, Kinks 3, Kink size 0.04, Smooth, Pull (0, 0.4, 0), Random 0.4 | A Sweep with **Radius along the path** from 1 to 0.5 |
| **Roots** | A spline down into the ground | Levels 3, Angle 60, Width 0.6, Kinks 5, Smooth, Pull (0, −0.6, 0), Random 0.7 | The same |
| **Cracks** in the ground | A line on the ground, or several | Levels 3, Branches 3, Angle 50, Around the line **Left and right**, Plane **Ground**, Kinks 7, Kink size 0.12, Random 0.9 | **Distance to Lines**, seen from the **Top**, in a decal |
| **Veins** of a leaf | The middle line of the leaf | Levels 1, Branches 16, From 0.05, Angle 50, Left and right, a curve for Length by place, No kinks, Pull (0, 0.3, 0), Random 0.1 | **Distance to Lines** in the picture of the leaf |
| **Frost** on glass | A line from the edge of the glass | Levels 2, Branches 24, Angle 60, Left and right, Length 0.35, Length by place from 1.1 to 0.1, No kinks, Random 0.15 | **Distance to Lines**. For real crystals that grow, use the group [Snow Crystal](procedural.md#snow-crystals) |

Two Branches cards, one after the other, give levels with different rules: a few thick branches first, then many thin ones on all of them.

**Grass needs no branches.** A blade is a **Sweep** along a spline, with **Section** Strip and a **Radius along the path** that ends at 0. **Copy to Points** puts it on a meadow, and **Bend** with a formula that reads `Copy` moves each blade in the wind ([values of each copy](procedural-resources.md#letters-in-turn)). The blade of a **leaf** is made in the same way, or with a [Fill](procedural-resources.md#fill) of its outline.

## Good to know {#good-to-know}

- **The same seed gives the same lines**, in every engine. One more level leaves the other lines where they are.
- **Distance to Lines** multiplies its **Width** by that of each line, so thin branches are thin in a picture too.
- **The lines are made when the effect is built.** A game cannot change them while it plays. It can choose one of the **Variants**, and change all that the formulas say.
- **The source must be known then too:** a Procedural Spline, a Text with **Points** on **Curves**, or another Branches card. An Engine Spline comes from the game.
- **Cost:** each line has a skin of its own. A model that changes while it plays can have 16,384 vertices. If the message names this limit, take fewer **Levels** or **Variants** first, then fewer **Segments** and **Sides**.
- 6 levels, 64 branches on each line and 65,536 knots in all are the most.
