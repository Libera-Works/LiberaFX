# The grammar of Carina

Carina is the text of a graph. It stands in three places: the graphs of an effect file ([effect-ir.md](effect-ir.md), section 1), a Code node ([code-node.md](code-node.md)), and the `content` of a node's definition (#648). This page
is the one grammar for all three. `--node-content` reads every example here, so none can be out of date.

## Words

```text
line       = name "=" value                      a calculation, a number, or another name for a value
           | name ":" "input" Type [ "=" value ] a pin of the graph
           | "output" name "=" value             what the graph gives
           | "//" text | nothing                 also behind a line; a Code node and a content only
value      = choice
choice     = or [ "?" choice ":" choice ]
or         = and { "or" and }
and        = not { "and" not }
not        = { "not" } compared
compared   = sum [ ( "==" | "!=" | "<" | "<=" | ">" | ">=" ) sum ]
sum        = product { ( "+" | "-" ) product }
product    = single { ( "*" | "/" ) single }
single     = "-" single | "(" value ")" | call | turns | name [ "." pin ] | constant
call       = name { "." name } "(" [ argument { "," argument } ] ")" [ "." pin ]
argument   = [ pin ":" ] value
turns      = ( "sum" | "average" | "min" | "max" ) number "{" { name "=" value } value "}"
constant   = number | "(" number "," number … ")" | "true" | "false" | "'text'" | "." choice | word typed
typed      = number without a sign | "(" number ")" | "(" number "," number … ")" | "true" | "false" | "'text'"
word       = "scalar" | "int" | "bool" | "string" | "vector2" | "vector3" | "vector4" | "color"
Type       = "Scalar" | "Vector2" | "Vector3" | "Vector4" | "Color" | "Int" | "Bool" | "Matrix" | …
name, pin  = letter or "_", then letters, digits and "_"; anything else stands in backticks: `Spawn requests`
```

- **Each calculation is a node of its own**, also one inside another. Nothing joins two of them.
- **The order of the lines means nothing**, except inside `on`. A line can be read above the place where it stands.
- **No line changes a name that has a value.** Two lines with one name are a mistake.
- A value without a pin name goes to the next pin: `clamp(x, 0, 1)`. A node with several outputs is read as `place.position`; without a pin it is the first one.
- A line that is a plain number is a node. A number inside a call stands in the box of that call.
- A constant has a word in front only when the pin could take it as something else: `strength: scalar 2`. A number below zero has brackets then: `strength: scalar (-2)`.
- No type is a kept word. It is a type only with a constant directly behind it, where a name never has one, so a line may be called `color` or `scalar`. A minus is no constant: `scalar -1` and `scalar - 1` take one from the line `scalar`.
- A name directly before a bracket is a call wherever a call can stand: `vector3 (1, 2, 3)` in a Code node is the card Compose Vector3. Inside the brackets of a call in a graph no call can stand, and there it is the constant.
- `c ? a : b` calculates both sides, and so do `and` and `or`. Only a question about a setting of a content is different (below).
- A number goes beside a vector where the card Add takes it: `v * 2`.

## In a graph of an effect

Each operation has a line of its own: no brackets, comparisons, choices, comments or turns. In addition:

```text
line       = call                                a node whose value nobody reads
           | name ":" "capture" Type             an input that is fixed at the spawn
           | "signal" name ":" Type              a Signal of the game
           | "on" name [ "." pin ] "{"           what happens when a Signal comes; lines in their order, then "}"
```

```carina graph
emissionStart = emissionStart()
on emissionStart {
  initialBurst = burst(value: 10)
}
emitterRate = emitterRate(rate: 300)
add = emitterRate + initialBurst
output `Spawn requests` = add
```

## In a Code node

```carina code
Age   : input Scalar
Tint  : input Color = (1, 0.5, 0.2, 1)
Speed : input Vector3 = (0, 1, 0)

fade  = Age > 1 and not (Age > 3) ? 1 - (Age - 1) / 2 : Age   // both sides are calculated
waves = sum 3 {
    n = index + 1
    sin(Age * n) / n
}
output Colour = Tint
output Push   = Speed * fade * waves
output Length = -lengthVector3(Speed)
```

No Signals, no `on`, no curves and no groups.

## In the definition of a node

`"content"` in the JSON file of a node is a list of such lines. The pins, settings and texts stand beside it as in every definition, and the converter puts the lines in the place of the card.

```json definition
{
  "schemaVersion": 1,
  "typeId": "648e0000-0000-4000-8000-0000000000aa",
  "namespace": "GrammarExample", "kind": "Arrow", "name": "Arrow", "group": "Examples",
  "portType": "Any", "portCategory": "Parameter",
  "inputPorts": [
    { "id": "value", "name": "Value" },
    { "id": "speed", "name": "Speed", "portType": "Float" },
    { "id": "clock", "name": "Clock", "portType": "Float" }
  ],
  "outputPorts": [{ "id": "value", "name": "Value" }, { "id": "turn", "name": "Turn", "portType": "Float" }],
  "parameters": [
    { "id": "value", "name": "Value", "type": "float", "defaultValue": 1 },
    { "id": "speed", "name": "Speed", "type": "float", "defaultValue": 2 },
    { "id": "wave", "name": "Wave", "type": "string", "defaultValue": "sine",
      "editor": { "kind": "choices", "choices": [{ "name": "Sine", "value": "sine" }, { "name": "Saw", "value": "saw" }] } },
    { "id": "half", "name": "Half", "type": "bool", "defaultValue": false }
  ],
  "resultLine": "moved",
  "content": [
    "Value : input Any",
    "Speed : input Scalar",
    "Clock : input Scalar = time",
    "Wave  : setting",
    "Half  : setting",
    "",
    "turn  = Clock * Speed",
    "wave  = Wave == .sine ? sin(turn) : fraction(turn)",
    "moved = Value * (Half ? 0.5 : 1) * wave",
    "output Value = moved",
    "output Turn  = turn"
  ]
}
```

| Form | Meaning |
| --- | --- |
| `Speed : input Scalar` | the pin or the number with the id `speed`. **Names of the definition begin with a capital letter here**, so a line may be called `speed`. The number of the card stands in the definition, not in the line |
| `Value : input Any` | a number or a vector, as wide as the first vector on such a pin. `"portType": "Any"` in the definition; a number beside a vector is spread |
| `Clock : input Scalar = time` | what the pin reads while no wire is there. Only for a pin without a number on the card |
| `Wave : setting` | a value of the card without a pin: a text, an enum, `bool` or `int` |
| `Wave == .sine ? a : b` | known when the effect is converted, so only one side is there. Also `!=`, `and`, `or`, `not`, a `bool` alone, and `<` and the others for an `int` |
| `f(mode: Wave)` | the setting is handed on to a setting of the same kind |
| `output Turn = …` | the output with the id `turn` |
| `"resultLine"` | the line that gets the id of the card, for what finds a node by it. Each other line has an id from the card and its name, so **a new name for a line is a new id** |

- Every pin, setting and output of the definition has a line. The types are those of the definition.
- A line that no wired output needs is not there, and nothing else is calculated or joined.
- A content may use nodes with a content, but not itself. One card gives at most 256 nodes, all together.
- A content is read when the first effect with its card is converted, not when the definitions load. `ContentReading.Check` reads it with every choice, width and place; a test does that for every definition.
- A mistake names the card, the node and the line: `'Beam' (Arrow, line 8 of its content): There is no line 'trun'. Did you mean turn?`

## Mistakes

Each line alone, in a Code node, with what it says:

```carina wrong
a = lenghtVector3((1, 2, 3)) // There is no call 'lenghtVector3'.
let a = 1 // 'let' is not needed.
a = 1 < 2 < 3 // Two comparisons are joined by 'and'
a = b // There is no line 'b'.
a = (1 + 2 // ')' is missing
a = scalar -1 // There is no line 'scalar'. For a number write scalar (-1).
a : setting // 'input'
on start { // The text of a Code node has no Signals.
```
