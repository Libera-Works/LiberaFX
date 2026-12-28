# Troubleshooting

## Nothing is seen or heard

Check in this order: connection and capabilities, compile errors, Owner Matrix wiring (unconnected = world origin),
camera framing, asset and material resolution, shader readiness, the renderer's Render Graph output (size, color,
alpha), effect lifetime and the Timeline range. For Field or topology effects also check tags, Write to World Field,
Exclude this effect and that the names read in the Effect Graph match the published names.

- `libera_preview_clients` returns `failures` for each peer (an effect that stopped: the reason and the node, #445)
  and `sentSignals` (how often each Output Signal card sent since the effect started, #352): read them when the user
  says that nothing is seen or heard.
- `libera_graph_status` lists the problems of the graph. A node framed red is not usable where it is.
- `libera_graph_not_drawn` lists what the engines and renderers of the project cannot draw.

## Where the cause is described

| What the user sees | Read |
|---|---|
| It stands at the world origin, or does not move with the actor | [placement-and-cameras](placement-and-cameras.md) |
| Particles do not react to a Field or to another effect | [fields-and-fluids](fields-and-fluids.md#world-field) |
| A fluid does not build, or carries nothing | [fields-and-fluids](fields-and-fluids.md#fluids) |
| A ribbon or a ◆ topology draws nothing | [topology-and-ribbons](topology-and-ribbons.md#draw-lines) |
| No births, or a burst comes late | [particles](particles.md#births), [time-and-signals](time-and-signals.md) |
| Plain white or square, a texture is missing | [materials-and-textures](materials-and-textures.md), [assets-and-engines](assets-and-engines.md) |
| Smoke in the wrong order, or cut off at the edge of the view | [renderers-and-render-graphs](renderers-and-render-graphs.md#sort-and-bounds) |
| Something else in front, or gone at a distance or a quality tier | [draw-order-and-quality](draw-order-and-quality.md) |
| Slow, or gone only in the game (budget, limits) | [optimize-and-measure](optimize-and-measure.md#limits-and-costs) |
| The effect does not end, or ends too soon | [time-and-signals](time-and-signals.md#end-an-effect) |
| "Missing asset", "Unknown node" | [files-and-libraries](files-and-libraries.md#missing-assets), [graph-editing](graph-editing.md#change) |

The user guide has a page `troubleshooting` for faults of the engines and of the installation.
