# LIBERA FX Architecture & Design Principles

## 1. Single Unified Binary Format (`.lfxp`)
- **There is always ONE binary format (`LFXP`)** — never introduce separate extension formats, purpose-specific wrapper binaries, or sidecar-only delivery paths.
- New capabilities (such as CPU Ribbon, Topology, or future Fields) must live as optional first-class sections/entries inside the standard `SpawnableGroupPackage` / `LFXP` format so that all existing and new nodes coexist seamlessly.

## 2. Unrestricted Graph Authoring & Faithful Execution
- **Everything a user naturally expects to do in the graph must work out of the box** (barring hard physical limits like memory capacity).
- Any node placed in the graph must execute where it is placed — **do not** impose artificial restrictions on which renderers can be placed inside vs. outside a `Spawnable`, or ban mixing ordinary `CPU Particle (Sprite)`, `GPU Particle`, `ModelDraw`, `OnStart`, and `Ribbon` systems in the same graph.
- `Ribbon`, `Topology`, and future `Field` features are **opt-in per system / renderer**: systems that use them use them, systems that do not use them run normally side by side, and the compiled runtime output must faithfully reproduce what the user authored in the graph.

## 3. Render Graph Is Mandatory and Generic
- **Every renderer owns a Render Graph** (its child graph). How a particle is drawn per view (orientation, position, size, colour) is authored there, evaluated per *renderer × view × particle*, and never writes simulation state. There is no "no graph = legacy behaviour" path.
- A renderer declares a **Render Output contract** (output ids, widths, spaces, defaults) in its node definition; the editor, validator, compiler (LFRG embedded in the LFXP draw entry as `renderGraph`) and runtimes are generic over that contract. New or project-specific renderers get Render Graph editing automatically.
- Engine integrations are **glue only**: feed the view matrix and draw context to the Core `RenderGraphEvaluator`, convert outputs by declared space, and build geometry. Do not reintroduce engine-side billboard or camera math.
- Topology and future Field reads enter a Render Graph as new context nodes plus input sources, not as renderer options.
