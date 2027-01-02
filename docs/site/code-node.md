---
title: Write a calculation as text (Code)
---

[Home](index.md) · [Graph fundamentals](authoring.md) · [Groups](groups.md) · [Carina](carina.md)

# Write a calculation as text (Code)

A **Code** node holds a calculation as lines of text. Use it when a calculation would fill the screen with small cards, and its steps are easier to read one below the other.

It is a [Graph Group](groups.md) that is shown as text. Each calculation becomes an ordinary node, so it costs the same as the cards would, and gives the same values.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Your first Code node {#first}

1. Right-click an empty place of the graph, type `code` and choose **Code**. It is also in the Node List.
2. Double-click the node. Its text takes the place of the graph.
3. Write this text in place of the one that is there. It makes an ember glow up fast, flicker and fade:

```text
// How bright one ember is
Age  : input Scalar = 0.6
Life : input Scalar = 2

t       = clamp(Age / max(Life, 0.001))
flicker = 0.8 + 0.2 * sin(Age * 40)
fade    = t * 8 * (1 - t)

output Brightness = clamp(fade * flicker)
```

The node now has the pins **Age**, **Life** and **Brightness**. Go back with the breadcrumbs and wire them as on every node.

Beside each line stands its value now. It is calculated with the values of the inputs in the text; while the effect plays, each particle has its own.

## The lines {#lines}

| You write | It is |
| --- | --- |
| `Age : input Scalar = 0` | an input pin, its type, and the value while nothing is wired to it |
| `output Brightness = …` | an output pin. Its type follows from the calculation |
| `fade = …` | a value with a name. Other lines read it by this name |
| `// …` | a comment, on a line of its own or behind a line |

- **Types of inputs:** `Scalar`, `Int`, `Bool`, `Vector2`, `Vector3`, `Vector4`, `Color` and `Matrix`.
- **The order of the lines does not matter.** A line may use a name that stands further down. Two lines that need each other's value are a mistake.
- **A name with spaces** stands in backticks: `` `Place in the letter` ``. Names may be in any language. `color` or `scalar` is a name like any other: `scalar -1` takes one from that line. The number with its type is `scalar (-1)`.
- **Your text stays as you wrote it,** with its spaces, empty lines and comments, in the file too.

## What you can calculate with {#calculate}

- **Numbers and signs:** `+` `-` `*` `/`, brackets, and a minus in front.
- **Vectors:** `(0, 1, 0)` of numbers, `vector3(x, 0, z)` of other values.
- **One part of a value:** `velocity.y` reads the output **Y** of a node that splits a vector, such as `velocity = breakVector3(Velocity)`.
- **Every node that gives a value** and can stand in this place, by its call name: `sin(x)`, `clamp(x, 0, 1)`, `lerp(a, b, t)`, `randomScalar(min: 0, max: 1)`. The list that opens while you type has them all, each with a few words. **Tab** or **Enter** takes a word, **Ctrl+Space** opens the list.

### Conditions {#conditions}

```text
Age : input Scalar = 1
young   = Age < 0.5
strong  = young or Age > 1.5 and Age < 2
output Size = strong ? 2 : 1
```

- **Compare** two numbers with `<` `<=` `==` `!=` `>=` `>`. The result is true or false.
- **Join** them with `and`, `or` and `not`. Without brackets, `not` comes first, then `and`, then `or`. Write `a < b and b < c`, not `a < b < c`.
- **Choose** with `condition ? a : b`: the value before the colon when the condition is true, the one behind it when it is false.

Both sides of a choice are calculated, and one of them is taken. So a choice does not save time.

## Look at the neighbours: several turns {#turns}

A blur mixes a pixel with the ones above, below, left and right of it. The calculation is the same four times, only the direction differs. Write it once, and say how often and what to do with the results:

```text
step : input Scalar = 0.01

around = average 4 {
    angle = index * 1.5708
    image.textureSample(uv: image.uv + vector2(cos(angle), sin(angle)) * step)
}

output Blurred = around
```

`index` is 0, 1, 2 and 3, so the angle points right, down, left and up. `average` takes the middle of the four colours. This text belongs in the graph of a [Procedural Material](#picture).

| You write | You get | Good for |
| --- | --- | --- |
| `average 4 { … }` | the middle of the values | a blur |
| `max 8 { … }` | the largest value | an outline |
| `sum 4 { … }` | all values added | waves on top of each other |
| `min 6 { … }` | the smallest value | the distance to the nearest point |

**An outline:** the strongest alpha around a pixel, without its own.

```text
width : input Scalar = 0.01

own = image.textureSample()
near = max 8 {
    angle = index * 0.7854
    s = image.textureSample(uv: image.uv + vector2(cos(angle), sin(angle)) * width)
    s.alpha
}

output Outline = near - own.alpha
```

**Waves:** each one is faster and weaker than the one before.

```text
Age : input Scalar = 0

output Height = sum 4 {
    n = index + 1
    sin(Age * n) / n
}
```

**The nearest of six points** on a circle:

```text
Position : input Vector3

output Distance = min 6 {
    angle = index * 1.0472
    lengthVector3(Position - vector3(cos(angle), 0, sin(angle)) * 50)
}
```

- **The last line** in the curly brackets is the value of a turn. The lines above it may have names, which count only there.
- **Inside you can read everything outside:** inputs, other lines and the result of another block. An input or output cannot stand inside, nor can a second block.
- **A short one fits in one line:** `sum 3 { n = index + 1; sin(Age * n) }`.
- **The number of turns** is a plain number from 1 to 64. All turns are calculated, none ends early. So 8 turns cost 8 times as much as one.
- **Vectors and colours** are taken part by part, a colour with its alpha.
- **A random number** is the same in every turn. For another one in each, write `randomScalar(sampleIndex: index)`.
- Beside a line inside stands its value in the first turn, as `0: 1.00`.

**Turn into nodes** gives the cards of every turn. When you turn those back into code, you get a line for each, and no block.

## Inputs and outputs in the Inspector {#inspector}

Select the Code node, or open it: the **Inspector** shows its inputs and outputs. You can change a name, a type and a value there, add a pin with **+**, and move or remove one with **…**. Each edit changes only the line of its pin. When you change a name, the lines that read it follow.

An edit in the text changes the Inspector in the same way, and **Undo** takes back both.

A pin keeps its wires while its name stays. When you remove a pin, or give it a type that does not fit, its wires go; the status line says so, and **Undo** brings them back.

## When something is wrong {#mistakes}

A mistake has a wave below it, and the first one is said at the foot of the page with its line. On the graph, the node shows it too. The last text without a mistake plays on until you have repaired it. Pins and wires stay meanwhile.

Some calculations run on the CPU but not on the GPU. If the particle card has **Runs on** set to GPU, such a line is marked in the same way, and its message begins with **On the GPU**. An example is a noise whose **Octaves** is calculated.

## Turn nodes into code, and back {#turn}

- **Nodes into code:** select them, right-click one and choose **Turn into Code**. The names of the cards become the names of the lines, and wires to the outside become pins. If a card cannot be written as text, a message names it and nothing changes.
- **Code into nodes:** right-click the Code node and choose **Turn into nodes**, or press the same button in the Inspector. You get a Graph Group with ordinary cards; your comments become one comment card.

Each is one step of Undo, and the effect looks the same before and after.

## Use it in other effects {#share}

In the Inspector, **Group asset** saves the Code node to the project library, and **Usable in** lists where it can be used. Both are there on the selected card and beside the open text. They work as for every [Graph Group](groups.md#reuse-it-in-other-effects): a locked asset shows its text for reading only.

## In a picture {#picture}

A Code node also works in the graph of a Procedural Texture or Material. There every line is calculated for each pixel.

```text
Speed : input Scalar = 2

r = image.radial(scale: 1.4)
wave = 0.5 + 0.5 * sin(r * 20 - time * Speed)

output Picture = r * wave * (1, 0.7, 0.3, 1)
```

- What only a picture has begins with `image.`: `image.uv`, `image.noise()`, `image.textureSample(uv: …)`. The list shows them while you type.
- `s.red`, `s.green`, `s.blue`, `s.alpha` (or `s.x` to `s.w`) take one channel out of a value.
- There are no conditions. `step(x, 0.5)` is 1 from 0.5 on and 0 below, so `no + (yes - no) * step(x, 0.5)` chooses between two values.
- The values of some nodes are fixed numbers, for example the limits of `clamp`. To mix by a calculated part, write `a + (b - a) * x` instead of `lerp`.
- Beside a line stands "–" when each pixel has its own value.

## A figure from a formula {#figure}

**File → New from template** has two effects to start from: **Figure from a formula (dots)** and **(lines)**. In both, the Code node **Figure** in the card's **Update** gives each point its place and its colour, from its number and the time. Change a line, and the figure follows at once.

- **The number of a point** is `particle.id() - 1`: 0, 1, 2 and so on. In the line figure, 128 points with following numbers are one line.
- **For more points**, change the numbers that the guide beside the cards names: **Burst**, **Capacity** and the input of **Figure**.

## What stays outside {#outside}

Signals, F-Curves, tables, pictures and nodes with a graph inside do not go into the text. Put their cards beside the Code node and bring the value in by an input. A text has at most 400 lines.

The bundled sample `CpuTextReveal` has a Code node in **Letters ▸ Spawn**: **When it lets go** works out the second in which each point of a letter drifts away.
