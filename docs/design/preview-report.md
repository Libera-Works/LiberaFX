# What a playing effect reports to the editor: the failed node, and the sent Signals (#445, #352)

An engine that shows the preview sends its statistics back (`preview-pane`, protocol 3, message `statistics`). Two more
things come the same way, for the person who builds the effect. Both are tools of the preview: a game gets neither, and no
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

`libera_spawnable_host_copy_preview_report` writes one JSON text for both:

```json
{"failure":{"result":9,"nodes":["…uuid…"]},"signals":[{"node":"…uuid…","count":3}]}
```

- An engine keeps it only for effects of the preview (Unreal `bKeepsPreviewReport`, Unity `KeepsPreviewReport`, Godot
  `_get_preview_report`) and sends it with the statistics as `effects`. An effect that failed is asked once, before it is destroyed.
- The editor reads it in `PreviewReport` with fixed limits, as everything that comes from outside.

Tests: `Tests/PreviewReportTests.cs` (`--preview-report`: the node of an error and the counts through Core, and what the editor shows), and in the
engines the test of the Signal values, which plays an effect with counted Signals and one that fails after half a second.
