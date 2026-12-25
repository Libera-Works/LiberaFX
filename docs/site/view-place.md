---
title: Effects in UI and 2D games
---

[Home](index.md) · [Game I/O](game-io.md) · [SDK and runtime reference](engine-integration.md)

# Effects in UI and 2D games

> **Audience:** Game Programmers (showing an effect in a menu or a 2D level) & Effect Artists (what works there).

A **View Place** is a rectangle of the screen that shows effects: a glow on a button, confetti on a result screen, hits in a 2D level. The effect itself stays an ordinary effect in metres. The game says where the rectangle is and how many pixels one metre has.

**Today the View Place exists in Godot.** Unity and Unreal get it with the same names; until then, show effects in their UI with a camera and a render texture of your own.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## An effect on a button

```gdscript
var place := LiberaFxViewPlace.add_view_place(button, "Button", Vector2.ZERO, button.size)
place.margin = 40
var glow := place.add_effect(preload("res://fx/button_glow.lfxp"))
button.pressed.connect(func(): glow.send_signal("Pressed"))
```

- `add_view_place(parent, view, position, size, pixels_per_metre = 100.0)` adds the place to a Control, a CanvasLayer or a Node2D. The position is the top left corner in the parent. A size of (0, 0) fills the parent.
- `add_effect(package)` plays the effect at the centre of the place and returns its `LiberaFxEffect`. The author need not prepare anything for it.
- The place is an ordinary Control. Move it, anchor it and free it like any other; you can also add a **LiberaFxViewPlace** node by hand in the scene. It takes no clicks, so the button below still works.
- When the place is freed, the effects added with `add_effect` go with it.

## How large the effect is

| Setting | Meaning |
| --- | --- |
| `pixels_per_metre` (100) | How many pixels show one metre. An effect 2 m wide is 200 pixels wide |
| `height_in_metres` (0 = off) | The height of the rectangle in metres, whatever its size in pixels. Use it for an effect that must fill a panel on every screen |
| `margin` (0) | Pixels around the rectangle in which effects are drawn too. Raise it when a glow or a spark ends in a straight line at the edge. Every pixel of margin is drawn, so keep it as small as it can be |

An effect that runs around the rectangle can ask for its size: give it a Vector2 **Input Property** named `PlaceSize`. `add_effect` sets it to the size of the place in metres and keeps it up to date.

## Many effects in one place

An effect of the game can also stand in a place by itself. The author sets its **Render View** to a tag, for example `Battle`; the game adds a place with the same tag and gives the effect a position from `place_to_world`:

```gdscript
hit.position = place.place_to_world(point)   # pixels from the place's top left corner
hit.restart()
```

- A tag has 1 to 32 letters, digits or `_`. `Game` is the view of the game itself and cannot be the tag of a place.
- A game can have **four tags**. Any number of places may share one tag; an effect shows only in the place it stands in.
- The tag of a place cannot change once effects are in it.

## A 2D level

One place covers the whole screen and follows the `Camera2D`:

```gdscript
# once, in the level: between the actors (z_index 0) and the foreground (z_index 10)
var place := LiberaFxViewPlace.add_view_place(level, "Battle", Vector2.ZERO, Vector2.ZERO)
place.follow_canvas = true
place.z_index = 5

# at each hit
hit.position = place.place_to_world(enemy.global_position)
hit.restart()
```

With `follow_canvas` on, `place_to_world` takes positions in the level. Effects stay where they are in the level while the camera moves, zooms and turns, so trails and smoke are right. Position, size, `margin` and `height_in_metres` do not count then.

All effects of a place lie in one layer. For effects behind and in front of the actors, use two places with two tags.

## In a paused game

The place goes on drawing. Its effect moves only if the effect's **Process Mode** is **Always**; turn on **Ignore Time Scale** too when the game pauses with a time scale of 0.

## What an author should know

A place looks like the same effect in the 3D scene of the same renderer. It has no scene behind the effect, though:

| Node or feature | In a View Place |
| --- | --- |
| Post process values, Distortion | Do nothing. A warning names the effect |
| Lit materials | No lights stand there. Use unlit materials |
| Soft distance, Depth Fade, scene collision, decals | Nothing there to fade against, hit or land on |
| Particles that fly towards the viewer | Do not grow: the camera has no perspective |
| The game's bloom | Does not see the UI. Draw a glow as a soft additive sprite |
| An additive **Engine Material** | Darkens what is behind the place. Use a material of LIBERA FX |

In the **Compatibility** renderer some parts of an effect do not play, in a place as in the 3D scene: see [what plays in Compatibility](godot-compatibility.md).

## What it costs

A place that is hidden, off the screen or without a playing effect draws nothing. An awake place draws one picture of its size. In Forward+ and Mobile it also copies the part of the screen behind it, so that light adds up as in the 3D scene; with **HDR 2D** on in the project settings there is no copy. Both costs grow with the number of pixels.

## When it does not look right

| What you see | What to do |
| --- | --- |
| Nothing, and an error in the output | The tag is empty, `Game`, not a valid name or the fifth one, or the parent is missing |
| Nothing, and no error | The effect of the game has another Render View than the place, or does not stand at a position from `place_to_world` |
| The effect ends in a straight line | Raise `margin` |
| The background is missing or wrong behind the effect | The place is in a `CanvasGroup` or under a parent with **Clip Children**. Godot makes no copy of the screen there. Move the place out, or turn on HDR 2D |
