---
title: LIBERA FX Carina
---

[Documentation home](index.md) · [How an effect runs](how-effects-run.md) · [Glossary](glossary.md)

# LIBERA FX Carina

> **Audience:** artists who have never written code, and programmers who review effects in Git. If you only use the editor, you do not need to know any of this.

Carina means the keel of a ship. Every LIBERA FX effect stands on it. From here, a free voyage begins.

**LIBERA FX Carina** stands between the editor and the engines. The graph in the editor and the text on this page are two views of the same effect, and the converter makes the `.lfxp` package from it (see [How an effect runs](how-effects-run.md)).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Read your first lines {#first-lines}

You can read what a graph does by treating each line as one node and each name inside brackets as a wire.

These six lines come from the bundled sample `HitFlash`, a flash that appears on a hit and then fades away:

```text
time = time()
oneHitEveryTwoSeconds = time * 0.5
timeSinceTheHit01 = fraction(oneHitEveryTwoSeconds)
fadeSpeed = timeSinceTheHit01 * -12
hitPulse10 = exp(fadeSpeed)
flashRed = hitPulse10 * 3
```

Start with the last two lines alone:

- `hitPulse10 = exp(fadeSpeed)` starts bright at the moment of the hit and fades towards zero.
- `flashRed = hitPulse10 * 3` scales that pulse so the hit flashes brightly and fades out.

Now read the four lines above them from top to bottom:

- `time = time()` reads the effect's running time.
- `oneHitEveryTwoSeconds = time * 0.5` runs at half speed, completing one cycle every two seconds.
- `timeSinceTheHit01 = fraction(oneHitEveryTwoSeconds)` keeps only the fractional part, looping from `0` to `1` between hits.
- `fadeSpeed = timeSinceTheHit01 * -12` turns that `0` to `1` ramp into a negative range for `exp` to decay quickly.

Every line follows four simple rules:

- **One line is one node** in the graph.
- **The word before `=`** is the name of the node (such as `hitPulse10` or `flashRed`).
- **The call after `=`** says which node it is (such as `time()`, `fraction(...)`, `exp(...)`, or `*`).
- **A name in the brackets** (or beside an operator) is a wire from the node with that name (for example, `fadeSpeed` in `exp(fadeSpeed)`).

## Values and names {#values}

Once you know how values, names and pins are written, you can read any node line in a graph.

- **Numbers** are written directly, such as `1.6`.
- **Vectors** stand in round brackets, such as `(0, 7.4, 0)`.
- **Vectors made of other values** are `vector2(x, y)`, `vector3(x, y, z)` and `vector4(x, y, z, w)`, such as `vector3(sideways, 0, forward)`.
- **One number** is a `Scalar` where a type or a call names it, such as `input Scalar` or `randomScalar(...)`.
- **Booleans** are `true` and `false`.
- **Text** stands in single quotes, such as `'additive'`.
- **Choices** start with a dot, such as `.Loop`.
- **Arguments** are given either by place or by pin name, such as `rate: 160` or `clamp(speed, min: 0, max: 5)`. The first test versions wrote some of them as `a:`, `b:` and `c:`; such files open, and the names of today are written when you save.
- **A calculation in an argument** is a node of its own in the text. In the editor you can write it [in the field of a value](authoring.md#formulas), such as `time * 0.5 + 1`; the project file then holds one line for each calculation, and `"layout"` says which field they belong to.
- **A number of another node** is `limits.max`: the value **Max** on the card `limits`. A name that is also an output reads the output.
- **Multiple outputs** are read with a dot, such as `particleAttributes.velocity`. Without a dot, the name reads the node's first output.
- **Names with spaces** stand in backticks, such as `` `Glow material` ``. The words of types need none: a line may be called `color` or `scalar`.
- **A number with its type** is `int 2`, where a pin could take it as something else. Below zero it has brackets, `int (-2)`, because `scalar -1` takes one from the line `scalar`.
- **A named reroute** is only a name: `` `Wind speed` = speed `` gives the value a second name, and other lines read `` `Wind speed` ``. The cards that you place to read it stand in `"layout"`, not in the code.
- **A calculation of several steps** can be written in the editor as the text of a [Code node](code-node.md). Its graph has `"view": "code"` in its `"settings"`, its lines stand in the file as you typed them, with their comments, and only there can you write conditions such as `x > 1 ? a : b` and turns such as `sum 8 { … }`. A saved asset with such a text for a picture also has `"picture": true`.
- **Arithmetic operators** `+`, `-`, `*` and `/` are one node each. Every other node is called by its name; you can see a node's call name in the saved project file.
- **Nodes without a readable value** need no name and no `=`. When a graph has several of the same kind, they have names all the same, such as `outputProperty2 = outputProperty(...)`.

## When something happens: on {#on}

Events and actions stand in `on` blocks, so you can tell at a glance what defines a value and what runs in order.

This example comes from the bundled sample `CpuFountain`, in stage `Spawn`:

```text
spawn = particle.stageEvent()
on spawn {
  particle.write(position: emitterPosition, velocity: upwardVelocity, color: initialTint, size: glowDiameter, life: particleLifetime)
}
spread = multiplyVector3(deterministicRandomDirection, (1.6, 0.8, 1.6))
upwardVelocity = addVector3(spread, (0, 7.4, 0))
particleLifetime = 1.6
```

- **Outside `on`**, the order of lines means nothing. These lines define values, and a line may use a name that stands further down in the text. Here, `particle.write(...)` uses `upwardVelocity` and `particleLifetime` even though both are written below the `on` block.
- **Inside `on`**, actions run in order from top to bottom when the event fires. Because `particle.write(...)` writes values rather than producing a readable output, it needs no name before it.

## Inputs, outputs and groups {#groups}

A group appears as a single call in the graph that uses it, while its own graph marks its inputs and outputs clearly.

Here is the group `normalizeAge` from the same `CpuFountain` sample:

```text
Age : input Scalar = 0
Life : input Scalar = 1
safeLife = max(Life, 1E-06)
ageLife = Age / safeLife
clamp01 = clamp(ageLife)
output `Normalized Age` = clamp01
```

And here is the line in the outer graph that uses it:

```text
normalizeAge = group(Age: particleAttributes.age, Life: particleAttributes.life)
```

- `Age : input Scalar = 0` and `Life : input Scalar = 1` declare the group's inputs, with their types and default values.
- **Types are written only at inputs and at Signals that come from the game.** The types of all other lines follow from the nodes and wires.
- ``output `Normalized Age` = clamp01`` exposes the result to the outer graph.
- In the outer graph, `group(...)` calls the group and wires values into its inputs by name.

## Where the text is {#file}

You can inspect or review any effect's Carina lines directly in its project file.

A `.lfxproj` file is one JSON file. Its `"graphs"` object holds each graph under the path of its line names, for example `"Fountain/update/normalizeAge"`.

Each graph entry can hold these fields:

| Field | What it holds |
| --- | --- |
| `"code"` | The Carina lines of the graph. |
| `"layout"` | Places and titles of the cards on screen. Moving cards never changes behaviour. A title is look only as well, except on a material, texture, model, vertex animation, particle system, fluid or Spawnable Group: there it is the name that engines and games use. A line without a place is arranged by itself. |
| `"data"` | Curves and tables that do not fit into a line. The line refers to them with `x: @`. |
| `"comments"` | Comments in the graph. |
| `"ids"` | Keeps the identity of nodes that games refer to. Do not edit it. |

Here is a small example of one graph entry in a `.lfxproj` file:

```json
"Fountain/update/normalizeAge": {
  "code": [
    "Age : input Scalar = 0",
    "Life : input Scalar = 1",
    "safeLife = max(Life, 1E-06)"
  ],
  "layout": { "safeLife": { "x": 330, "y": 0, "title": "Safe life" } }
}
```

## In Git and in a text editor {#git}

Diffs stay small and readable, and you can separate visual tidy-ups from logic changes in code review.

- **One node, one line:** changing one node changes one line in a Git diff.
- **Layout is separate:** moving a card changes only `"layout"`, leaving `"code"` untouched.
- **Editing by hand:** you can edit the lines in a text editor while the project is closed in LIBERA FX, then open the project again.
- **Renaming nodes:** renaming a card in the editor keeps its entry in `"ids"`, so it is safe for a game that refers to it by its ID. Materials, textures, models, vertex animations, particle systems, fluids and Spawnable Groups are different: engines and games find them by name, so a new name counts there. Renaming a line in a text editor creates a new node instead, so always rename nodes in the editor.

## When a line cannot be read {#closed-lines}

A broken Carina line does not lock you out of your effect or erase what you wrote.

- If LIBERA FX cannot read a line, the line keeps its text and appears as a closed card with the reason.
- The rest of the effect opens normally. If a graph cannot stand without the line, the card around it is closed too, until the line is repaired.
- Saving the project writes the unreadable line back unchanged.
- Only export stops until the line is repaired.

If the `.lfxproj` file is not valid JSON as a whole, the file does not open, and the error message says at which line the problem is.

## What Carina is not {#limits}

Carina stays a direct text form of the node graph and nothing more.

- **No hidden code:** Carina holds the nodes that you place and nothing else. There is nothing in the text that the graph does not show.
- **No merged instructions:** several nodes are never joined into one instruction (see [How an effect runs](how-effects-run.md)).
- **Not a shader language:** Carina is the program, and the VMs run it. The converter is the compiler: it turns the Carina text into instructions in the `.lfxp` package, and the VMs on the CPU and the GPU read those. The shader language is **Vela**, the sails to this keel: engine programmers write the GPU VM and the other runtime shaders in it (`.lsl` files). An effect needs no Vela, and changing an effect compiles no shader. See [LIBERA FX Vela](shader-language.md).

## Quick reference {#reference}

| Form | Meaning |
| --- | --- |
| `name = call(argument, pin: value)` | A node named `name`, with an argument by place and an argument by pin name. |
| `name = a * b` | One arithmetic node (`+`, `-`, `*`, `/`). |
| `name = other` | A named reroute: a value with a name of its own. |
| `name = vector3(x, y, z)` | A vector made of three values (also `vector2`, `vector4`). |
| `call(...)` | A node without a readable value; it needs no name. |
| `name.output` | One named output of a node with several outputs (without a dot, the first output). |
| `name : input Scalar = 0` | A group input with its type and default value. |
| `output name = value` | A group output exposing a value. |
| `on name { ... }` | Actions that run from top to bottom when the event `name` happens. |
| `` `a name with spaces` `` | A name that contains spaces. |
| `x: @` | A pin whose curve or table is stored in `"data"`. |

This table covers syntax forms only and does not list all calls. You can see the name of any node's call in the saved `.lfxproj` file.
