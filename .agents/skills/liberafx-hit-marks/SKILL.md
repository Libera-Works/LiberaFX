---
name: liberafx-hit-marks
description: Make or judge a hit mark (the flash where an attack lands) in LIBERA FX so that it looks like a game's. Gives its clock, layers, sizes, colours, weak to critical, elements, common mistakes and what to check in the pictures. Use when asked for a hit, impact, contact flash, parry or critical effect, or when one looks like a glow ball.
---

# Hit marks

A hit mark lives 0.2 s, 12 pictures at 60 a second. The player does not look at it: it is felt. So the order of
events counts more than detail, and it must be judged picture by picture, not in motion.

Start from a sample: `HitMarkBasic`, `HitMarkFire` or `HitMarkCritical`. Change colours and shapes, keep the clock.

## The clock

| Seconds | What is seen |
| --- | --- |
| 0 | A small white core. At once, light in the element's colour over a wide area. |
| 0.03-0.07 | Brightest and nearly at its largest. Spikes of uneven length, not a ball. |
| 0.07-0.13 | The core goes. The colour runs from white through the element to dark. A hole opens from the middle. |
| 0.13-0.20 | The body is over. It gets thin and torn. It does not fade as a whole. |
| 0.2-0.6 | One afterglow only: sparks, or black smoke, or a small ring and cross. |

Growth is over after 0.05 s; after that a layer grows by a tenth or two. Put the size in a Scalar F-Curve over
**Age** (seconds), not over Normalized Age, so that all layers keep one clock.

## Layers, from back to front

1. **Afterglow that covers** (smoke): alpha blend, behind everything, there from the start, grows from 0.1 s.
2. **Glow ball**: one soft sprite, the widest layer. This is the light of the hit; a real light is not needed.
   Full strength in the first picture, a fifth of it at half its life. If it stays longer than the body, a round ball is left.
3. **Body**: the shape that tells the kind. Needles, flames, or shards; it leaves the middle.
4. **Core**: one small white sprite, a third of the body, gone by 0.13 s.
5. **Dark edge**: black, ragged spikes just outside the body, alpha blend, a tenth larger than the body and gone with it. Draw it
   behind the body. It keeps the outline in front of a white sky or snow, where added light cannot be seen.
6. **Sparks**: 10 to 20, long along their speed. Fast (12-30 m/s for a mark of 5 m), Drag 8 or more, so that they
   stop within 0.1 s. Thinner to the end.

The body, not the light, carries the mark: a flat shape with an outline. Layers of added light alone look right on grey and have no outline.

Scale the whole mark with the owner, about the size of the body part that is hit up to the size of the character.

## Colour

- One family of colours: white, light, element, dark. White only in the core.
- An additive colour far above 1 turns into flat yellow or white: `[15, 4.6, 1]` shows as yellow wherever its
  shape is above a quarter. Keep the second channel of the body below 1 (`[3, 0.7, 0.08]`) and let the layers add
  up to white in the middle.
- Many additive sprites on one place add up to flat yellow too. Draw flames with alpha blend and a colour a little
  above 1; only the glow, the core and the sparks add light.
- Inside fire, let the amount that is left choose the colour: a Color Ramp from red (thin) to yellow (thick).

## How strong

| | Weak | Medium | Strong | Critical |
| --- | --- | --- | --- | --- |
| Size | 0.5 | 1 | 1.5 | 1.5 |
| Spikes | 3-4 | 6 | 8 | 7, shorter |
| Sparks | 5 | 16 | 25 | 18 |
| Body ends | 0.12 s | 0.2 s | 0.25 s | 0.15 s |
| Stays | nothing | sparks | sparks, smoke | thin broken ring and long cross to 0.35 s |

Stronger means larger and more spikes, not longer. A critical hit is told apart by its shape, not by its size.

## Elements

Two things tell the kind: the **shape of the pieces** and the **afterglow**. Colour alone is not enough.

| Kind | Pieces | Afterglow |
| --- | --- | --- |
| Plain | Needles, orange to red | Sparks |
| Fire | Flames that fly out, stop and are eaten | Black smoke, embers |
| Lightning | Thin bent lines that change place every 0.03 s | Two or three short arcs |
| Ice | Hard triangles, light blue, no glow inside | Small glints that fall |
| Dark | Dark shards in front of a violet light | A violet haze that closes |
| Light | Long thin rays | Small crosses that blink |

## How to make it

- **Needles, all in one sprite**: Polar UV, then Tiles (Bricks, one tile across for each needle, Seed input from Particle Seed). Cell value
  shifts each needle to the side and gives it its own length; Radial on Cell UV makes it soft. Make the sprite longer than high (height 0.45 to 0.7),
  or the burst looks like a flower. HitMarkBasic does this. One sprite
  covers less than half the pixels of five that lie on each other.
- **One needle for each particle**, when the needles must fly: Radial after a Transform UV that makes it narrow (scale U 10), then a Color
  Ramp from 1 to 0. Emit 5 or 6, turned in even steps plus a little random, each with its own size.
- **Hole from the middle**: Radial minus a Color Ramp of the Particle Normalized Age, then Smoothstep.
- **Torn flame or smoke**: Noise (fBm) minus what Life has eaten, minus the rim of the sprite (Radial through a Color
  Ramp), then a Color Ramp that gives colour and alpha.
- **Each particle its own noise**: Warp UV with the Particle Seed as Offset, Amplitude 9, before the noise.
- **A coarse noise**: Noise with Scale 16 behind a Transform UV of 0.1 to 0.2, not Scale 2. A noise tiles, so Scale 2 has only four
  different corners: it repeats, and with some seeds it is dark everywhere and the shape never appears.
- **Different each time**: random rotation and length for the body; the seed of the effect changes the rest.

## Common mistakes

- A round glow with sparks. There is no body: add spikes or flames.
- It fades as a whole. Take away area (hole, noise, thin sizes) and keep what is left bright.
- It grows slowly. At 0.05 s it must be nearly at its largest.
- Flames end as round balls: the distance from the middle decides what is left. Let the noise decide.
- All pieces look alike: they read the same place of the noise.
- Too many afterglows. Choose one.
- Smoke that nobody sees, because it was checked on black.
- Only added light: on a bright background nothing is left.
- A shake of the camera or a flash of the screen in the effect. That is the game's: add an Output Signal and name it in your report.

## Check in the pictures

`libera_preview_pictures` with `times` 0, 0.03, 0.07, 0.1, 0.13, 0.17, 0.2, 0.27, 0.35, 0.5 on its grey background,
and `compare: true` after each change. Then once with another `seed`, and once each with
`background` [1, 1, 1] and [0, 0, 0].

1. Picture 1 already lights a wide area.
2. The picture at 0.03 or 0.07 s is the strongest, and its outline has points.
3. At 0.1 s the middle is darker than what is around it (a critical hit keeps its cross).
4. At 0.2 s the body is gone; what is left can be named in one word.
5. White is in the core only. No large area has one flat colour.
6. Made small (64 pixels), the kind can still be told.
7. With another seed it is the same kind, but not the same picture.
8. On white the outline with its points can still be seen.
