# What a playing effect reports to the editor: the failed node, replaced values and the sent Signals (#445, #581, #352)

An engine that shows the preview sends its statistics back (`preview-pane`, protocol 3, message `statistics`). Three more
things come the same way, for the person who builds the effect. They are tools of the preview: a game does not get them, and no
package holds anything for them (format versions stay 1).

## 1. The node of an error

**Before:** an effect that stopped with an error gave a number (`result 9`). Which of 200 cards it was had to be guessed.

**Now:** the status bar says *The effect stopped at "Divide": a division by 0 (result 9)*, and **Show the node** opens the graph
that holds the card, selects it and marks it.

- `Instance::evaluate` returns through `Instance::failed(node, result)` where a node fails. That is the only change in the
  running code: two assignments on the way out. **An effect without an error pays nothing.** No source map is written, no node
  is counted.
- Who the node is gets looked up when somebody asks (`Program::nodesAround`, `LbEvaluationFailure.cpp`). The compiler makes nodes
  of its own, which have no card, so the answer is a list: the node itself, then its neighbours along the wires, nearest first, at
  most 64. The editor takes the first id that is a card of the sent effect. When that is not the node itself, the text says
  *in or beside*, not *at*.
- A particle's program and a Spawnable Group's program have the same path. The host asks the instance that failed.
- Errors outside of the graph's program (a missing shader, no memory for a draw) have a result and no node.
- The marked card goes back to normal when the graph is edited or the effect is sent again.
- MCP: `libera_preview_clients` has `failures` for each engine, `libera_preview_range` has `failure`, and the error of `libera_statistics` names the node.

**Before the effect plays**, *The project contains invalid node parameters* names the card, the parameter and the value
(`GraphValidator.ParameterProblem`).

### A value that the effect plays on without (#581)

A value that a node does not take never ends an effect (user, 2026-12-26): an effect must not vanish in a game. The node takes 0 or
the nearest value that makes sense, and tells it.

- A node's function writes its outputs with the good value and returns `Result::ValueReplaced` with a text (`call.note`). The callers
  look at it only where they already look at an error. **A good value costs nothing.**
- `ValueNotes` (`LbValueNotes.h`) keeps what was told: one note for each node and *package*, not for each playing effect, at most 64. A
  hundred plays tell a wrong node once. An edit in the preview empties it, so what is still wrong is told again.
- The text also goes where the messages of Point Sets go, so every engine writes it to its log, with the name of the Spawnable
  Group. A package holds no names of single nodes; the editor finds the card from the ids.
- The texts have a key (`LbValueNoteTexts.h`). The editor shows `PlayNote.<key>` in its own language. A new text needs a key there, in
  `EffectValueNote.Known` and in both `PlayNote` files; the test compares them.
- GPU particles: the values that a graph wires into them go through `SpawnableHost::gpuBirths` in every engine. A value inside of a GPU
  program is made good in the same way, but it cannot be told: a shader has nobody to tell it to.
- MCP: `libera_preview_clients` has `replacedValues` for each engine.

What still ends an effect: a package that is broken, too new or has a value of the wrong type; no memory; a node of the project
that this program does not have; a wrong call by the engine.

## 2. Sent Signals

*Window → Debug → Show sent Signals*: beside each Output Signal card the number it sent, a bar above the card when it sent
in the last second, and a list in the panel. Off at every start, not saved, nothing in the normal preview (decided by the user, 2026-12-23).

- Core counts at the one place where every Output Signal of the effect, its groups and its particles passes: one addition of
  a number for each sent Signal, always. The switch in the editor only decides what is *shown*. *Why not a switch in the engine:*
  it would need a message to the engine and a branch, which costs as much as the addition.
- The count begins when the effect starts, so it begins again at a Restart. Several cards with one name count apart.
- MCP: `libera_preview_clients` has `sentSignals`, without any switch.
- Instances of a Spawnable Group count together, for the card inside the group.
- The count is taken when the Signal is sent, not when the game has handled it. "Sent, and nobody plays a sound" is what it is for.

## 3. The way back

`libera_spawnable_host_copy_preview_report` writes one JSON text for all of them:

```json
{"failure":{"result":9,"nodes":["…uuid…"]},"values":[{"note":"Burst","nodes":["…uuid…"]}],"signals":[{"node":"…uuid…","count":3}]}
```

- An engine keeps it only for effects of the preview (Unreal `bKeepsPreviewReport`, Unity `KeepsPreviewReport`, Godot
  `_get_preview_report`) and sends it with the statistics as `effects`. An effect that failed is asked once, before it is destroyed.
- `failure` and `values` are left out when there is nothing to tell.
- The editor reads it in `PreviewReport` with fixed limits, as everything that comes from outside.

Tests: `Tests/PreviewReportTests.cs` (`--preview-report`: the node of an error, the replaced values and the counts through Core, and what the editor shows), and in the
engines the test of the Signal values, which plays an effect with counted Signals and one that fails after half a second.
