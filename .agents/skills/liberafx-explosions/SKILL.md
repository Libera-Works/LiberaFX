---
name: liberafx-explosions
description: Make or judge an explosion in LIBERA FX so that it reads as one on any background. Gives its order, layers, the change from fire to smoke, ground and air, the ending and what to check in the pictures. Use when asked for an explosion, blast, detonation or burst, or when one looks like an orange glow ball.
---

# Explosions

Read `liberafx-hit-marks` first: the order light, body, remains, the white core, and "take area away, do not fade"
hold here too. This page has what an explosion needs beyond that. Start from the sample `ReferenceExplosion`.

The seconds below are places to start from, for an explosion of 4 to 6 m. They were not measured: move them until the pictures are right.

## Which one is it

| | On the ground | In the air |
| --- | --- | --- |
| Shape | Up and to the sides, flat below | All directions |
| Ring | Runs along the ground, with dust | Thin, or none |
| Pieces | Fly in an arc and fall | Fly out and go dark |

A fire that burns on for seconds is another kind: use it after an explosion, and do not give it these times.

## Order

| Seconds | What is seen |
| --- | --- |
| 0 | Flash: white, small, with a dark ragged rim. Light over a wide area. |
| 0.03-0.1 | Long streaks of light, far beyond the blast. The fire opens to nearly its full size. |
| 0.1-0.4 | Fire and smoke together. Dark smoke grows **inside** the fire and takes its place from the outside in. |
| 0.4-1.5 | Smoke, slow, still growing a little. Some fire is left in its gaps. |
| End | A few short flickers of light, then a clean cut. |

- **Fire becomes smoke; smoke does not follow fire.** Emit both at the start, the smoke behind, and let the smoke grow
  while the fire is eaten. One material can do both: a Color Ramp from yellow through red to near black over Life.
- **The streaks may be three times as long as the blast.** What the player sees as its size and where it hurts are two things. Say in
  your report which of them you drew.
- **The end carries weight too.** An explosion that is gone at once feels light.

## Seen on every background

1. The main shape is a flat form with an outline, drawn with alpha blend. Additive light is the helper: on its own it has no outline, and it
   is gone in front of a white sky or snow.
2. Put in **one dark layer**: a ragged black rim just outside the flash, or dark smoke behind the fire. Alpha blend, never additive.
3. Put opposites together: bright and dark, round smoke and straight streaks.

## Few particles that look like many

- Short lives first: what counts is how many live at once.
- Several puffs in one sprite (a sheet or a noise), not one puff for each particle.
- Births spread over some hundredths of a second, and over some space: particles on the same place are paid for and not seen.
- Larger and fewer sprites cost more pixels each. Measure on the GPU before you call it faster.
- Set the limit from the distance of the camera and from how many go off at once, not from one alone.

## What the game does

The shake of the camera and a flash of the whole screen belong to the game: an effect does not change the picture of the game. Add an
Output Signal at the moment of the flash, and tell the user its name and what it is for.

## Check in the pictures

`libera_preview_pictures` with `times` 0, 0.03, 0.07, 0.15, 0.3, 0.5, 0.8, 1.2, 1.8, and `compare: true` after each change. Take the sheet
three times: default grey, `background` [1, 1, 1] and `background` [0, 0, 0].

1. On white, the flash and the fire still have an outline.
2. On black, the smoke still has a form: some light on it, or fire in its gaps.
3. At 0.15 and 0.3 s fire and dark smoke are both there.
4. No picture between the fire and the smoke is nearly empty.
5. Made small (`size` 64), it is not a ball.
