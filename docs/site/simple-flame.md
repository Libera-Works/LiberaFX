---
title: Make a flame from a glow
---

[Home](index.md) · [Make your first fire](first-fire.md) · [Procedural resources](procedural-resources.md)

# Make a flame from a glow

> **For:** anyone who wants a small flame with few nodes, such as a candle or a torch. You need no texture and no code.

A round glow does not look like fire. Let two noises that rise pull it apart, and it does. That is the whole trick, and it takes four steps.

![The same candle at three moments: the flame stands, leans to the left and leans to the right](images/candle-flame.jpg)

There are three samples in `Assets/Samples`. In all of them, the flame is only a **Procedural Material** on a sprite.

- `CandleFlame.lfxproj` is the candle in the picture, ready to stand on a table.
- `SimpleFlame.lfxproj` is the recipe itself: small and easy to read, and the four steps below follow it. For a full fire with sparks and smoke, open `ReferenceFire.lfxproj` ([how it is made](first-fire.md)).
- `FlameInWind.lfxproj` is *SimpleFlame* [in moving air](#in-the-wind).

## The four steps {#steps}

Open `SimpleFlame.lfxproj` and double-click *Flame material*. Its steps stand in three blocks, from left to right. This is what they do:

![Four pictures: a wide round glow, the glow pulled into tongues, the tongues thin and pointed, and the same in fire colours](images/simple-flame-steps.png)

1. **A glow.** *Ball* is the distance from a point near the ground, and the **Curve** *Glow* makes it bright in the middle. It is wider than high.
2. **Displace it by a noise that rises.** Two **Displace** steps move the place where the glow is read. *Sway* is a wide, slow noise and pushes to the sides. *Tongues* is a finer, faster one and pulls upwards. A **Scroll UV** before each noise lets it rise. The Curve *Loose at the top* is their **Mask**: 0 at the foot, 1 at the top. So the foot stands still, and the top moves most.
3. **Cool it as it rises.** *Cooled* takes away more, the higher it is. The tongues get thin and end in points. Without this step the flame fills its sprite and is cut off at the top.
4. **Colours.** A **ColorRamp** makes colours of what is left: black, red, orange, yellow. It comes last, so the colours never smear.

[How Displace works, and its pitfalls](flame-picture.md#use-displace).

## What I want, what I change {#change}

| I want | I change |
| --- | --- |
| A higher flame | **Strength** of *Torn* up, or the Curve *Cooler above* down |
| Calmer, or wilder | **Strength** of *Swayed* and *Torn* |
| A faster flame | **Seconds** of *Sway rises* and *Tongues rises* down |
| More and finer tongues | The first **Scale** of *Tongues* up |
| A foot that also moves | *Loose at the top*: let it leave 0 earlier |
| Another colour, such as a blue or green fire | The keys of *Colours*. Keep the first one black |
| A fuller fire | **Emission → Burst**: 3 or 4 sprites instead of 2. Then make *Colours* darker, because Additive adds them up |
| A larger or smaller fire | **Size** in **Spawn**, and the height in *Its place* by the same factor |
| A flame that shows on a bright background | **Blend** of the material to **Alpha**, and an opacity in the keys of *Colours* |

## No two are alike {#own-noise}

In **Spawn**, a **Random Scalar** gives each sprite a number, and **Set Material Param** hands it to the material as *Own place*. The material adds it to the place where it reads its noises. So ten candles on a table lean at ten different times. The two sprites of *SimpleFlame* differ in the same way, and stand a few centimetres apart: the fire has some depth when you walk around it.

A noise that rises comes back after some time. The sprite therefore shows only a small part of it (*Sway, a part*), and the two noises need different times. Nobody sees a repeat.

## The candle {#candle}

*CandleFlame* is built in the same way, with three differences:

- **The shape** is not a ball but two Curves, *Side to side* minus *Thin upwards*: thin at the wick, wide, then a point.
- **The air is calm.** *Lean* takes 23 seconds for one turn. Now and then the flame leans, and most of the time it stands.
- **The light** is dim and orange around the wick, and the rim at the base is blue. That dark zone is what makes it look like a candle and not like a drop of light.

Put the effect where the wick comes out of the wax. The wax, the wick and the light on the table belong to your scene: a warm point light that hardly flickers does more for the candle than any change of the flame.

## The flame in the wind {#in-the-wind}

![The same flame and its smoke at four moments: upright in calm air, then bent to the right by a gust](images/flame-in-wind.jpg)

*FlameInWind* has one step more than *SimpleFlame*. A [Fluid 2D](fluid.md) moves the air around the flame, and a Displace step bends the flame with that air:

- The fluid *Air and smoke* is 6 m wide. The World Field *Breeze* blows on it from the left, and slow eddies in the fluid make gusts and calm moments. Its **Display** settings give `FieldOutput` to *Flame material* and `ColorOutput` to *Smoke material*.
- In *Flame material*, the Texture node *Air* reads how fast the air moves. *Place in the air* finds the sprite in the larger fluid.
- *Bent by the wind* is a **Displace** that reads its map as **Velocity (of a fluid)**. The Curve *Bends more above* is its mask, so the foot stays where it is.
- *Smoke material* shows the color of the same fluid. So the smoke goes where the flame points.

The sprite is twice as wide as in *SimpleFlame*: a bent flame needs room. More wind: **Strength** of *Breeze* up. A flame that bends more: **Strength** of *Bent by the wind* up. Look at it along +Z; [from behind it leans the other way](fluid.md#bend-a-picture).

## What it costs {#cost}

The engine works out the material for each pixel that a sprite covers. A far flame costs next to nothing, a flame that fills the screen costs most. *SimpleFlame* has 21 nodes and *CandleFlame* 25, with two noises each. There is no texture, so the flame stays sharp when the camera comes near, and it needs no graphics memory of its own. *FlameInWind* also needs its fluid, 216 × 88 cells in each frame, so use it for one large fire and not for every torch.

## Nodes or a flipbook? {#flipbook}

A sheet of pictures can show the same flame. LIBERA writes one for you. Each way has its place:

| | Nodes | A sheet of pictures |
| --- | --- | --- |
| Cost of a pixel | About 25 steps with two noises | One or two texture reads: the cheapest there is |
| A visible repeat | None | After the length of the sheet, 6 seconds here |
| Ten copies | All different | All the same, unless each one starts at another time |
| Close to the camera | Sharp | Blurred, as soon as a picture is smaller than its place on the screen |
| Graphics memory | None | About 5 MB for 64 pictures of 96 × 160, less when the engine compresses them |
| Another colour | Change *Colours* | Write the sheet again, or only tint it |

Use the nodes for a candle on a table. Use a sheet on slower graphics hardware, or for hundreds of candles far away.

![The live candle on the left, and on the right the same candle from a sheet](images/simple-flame-flipbook.jpg)

To write the candle as a sheet:

1. Work on a copy of *CandleFlame*. Open *Flame material* and delete *Own place*: a picture knows no particle.
2. **Close the loop.** Both **Scroll UV** nodes make whole turns in their **Seconds**. Give them the same length as the sheet: 6 in *Lean rises* and in *Flicker rises*. So that the flame does not get hasty, a noise needs fewer cells in that time: set the second **Scale** of *Lean* to 2 and of *Flicker* to 8. In *Lean, a part* and *Flicker, a part* set the second **Scale** to 0.24 and 0.125, and the tongue keeps its shape.
3. Open the cost of the picture and press **Make this a texture**. Now a **Procedural Texture** makes the picture, and the material only reads it.
4. **Give it alpha.** Open the texture. Put an **AlphaMask** last: **A** is the flame, and **B** is *Flickers* through a **Curve** that goes from 0 to 1 between 0 and 0.25. Without it the sheet has a black background.
5. Right-click the texture and choose **Write pictures…** Set 96 × 160, 64 **Frames** and a **Length** of 6. Leave **Loop** off, because the noises close the loop already. [More about writing pictures](procedural-resources.md#write-pictures).
6. Press **Open in the sprite editor** and apply the animation to the particle. The sprite now has the built-in **Sprite material** with the PNG. A PNG holds nothing brighter than 1, so multiply the particle's color in **Spawn** by the number that the window gives, here 2.68.
7. Turn on **Frame blending** on the Sprite renderer. The sheet has about 11 pictures a second, and without it the flame jerks.

If you skip step 2, the flame jumps once in each round. **Loop** in the window hides the jump, but for a moment you see two flames, one through the other. It is the way out for a picture that has no whole turns.

## Next steps

- [Draw a flame with nodes](flame-picture.md), for a large flame with a shape of its own.
- [Make your first fire](first-fire.md), with sparks and smoke.
- [All steps for pictures](procedural-resources.md#shape-a-picture).
