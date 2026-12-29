---
title: Release notes
---

# Release notes

Choose a version to see its changes, upgrade requirements and verified environments.
Each release keeps its own page. Update the editor, converter and engine SDKs together.

| Version | Released | Changes |
| --- | --- | --- |
| [2026.12.613 Preview](releases/2026.12.613.md) | 2026-12-29 | Particles as lights, GPU particles that can do almost all that CPU particles can, new noise and tile pictures, Vertex Animation, new water and lit smoke, text and point files, one way to control an effect from the game, effects in animations and cutscenes, templates and a new look of the editor. **Read "Before you update" first:** a fault of 2026.12.583 can delete graphs; replace removed nodes, export every effect again, and place effects again in your engine. |
| [2026.12.583 Preview](releases/2026.12.583.md) | 2026-12-21 | Fix: a project with an Effect node opens again after its first save or a save to another folder, files saved by the two versions before too. From 2026.12.579, no conversion and no new export. |
| [2026.12.579 Preview](releases/2026.12.579.md) | 2026-12-21 | Procedural graphs with Merge, Copy to Points and Sweep, a Constraint graph with shapes and tearing, materials that decide the blending (Opaque and Masked too), ribbon materials in pixels, values by name, your own node packs, faster start and new samples. Projects need two conversion scripts; export every effect again. |
| [2026.12.574 Preview](releases/2026.12.574.md) | 2026-12-20 | Standard modules, noise and collision, events between particles, Decal and rebuilt Ribbon renderers, Effect nodes, Quality and LOD, split screen, signals with a value, game tags, Finish, fixed steps, shared draws and materials. Projects need converting and some parts rebuilding; export every effect again. |
| [2026.12.469 Preview](releases/2026.12.469.md) | 2026-12-12 | Bit-identical CPU results on every platform, a typed VM (faster, smaller CPU particles), large worlds and exact time, growing prepared pools, render targets and Post Process, Draw Order, camera and orientation, constraints, goals, SDF and baking, custom engines, UE 5.8 / 5.9. |
| [2026.12.376 Preview](releases/2026.12.376.md) | 2026-12-09 | Point Sets with Point Attributes and the Attribute card flow, curves (Procedural / Engine Spline, Sample / Follow Curve, Curve Field), Field kinds and Fluid Field, engine resources per engine with target engines and per-engine export, Engine Texture node, and a documentation audit. |
| [2026.12.369 Preview](releases/2026.12.369.md) | 2026-12-09 | Sprites through materials on every engine, Direct Draw and model renderers, world placement (Owner Matrix), World Field components, lingering wind and Scene Depth, Fluid 3D in Unity and Godot, and retaken editor screenshots. |
| [2026.12.333 Preview](releases/2026.12.333.md) | 2026-12-08 | LIBERA FX rename, World Field / Local Field across effects (Flow Map Field), Fluid 3D (UE), per-particle Topology Graphs with Custom Topology and Ribbon renderers, one Libera Shader SDK for Unreal / Unity / Godot, and root overview cards in the editor. |
| [2026.12.280 Preview](releases/2026.12.280.md) | 2026-12-03 | Type-conversion auto-insert, inline pin editors, Ribbon UV modes & curve interpolation, Topology DAG multi-parent & wire/auto-layout UX, `World CPU/GPU Particle` modules (`#92`), `Ease` node (31 easings.net curves), and UE 5.7 `UnrealGame` Win64 binary plugin. |
| [2026.11.191 Preview](releases/2026.11.191.md) | 2026-11-30 | CPU Particle multi-renderer Flow & auto-exposed renderer-labeled pins, data-driven `rendererTarget` & split `CpuParticleSpriteAnimationDraw`, streamlined `CpuParticleEmitterInput` / `Delta Matrix` / Signal `Burst`, and Solo/Mute visibility toggles. |
| [2026.11.169 Preview](releases/2026.11.169.md) | 2026-11-29 | Named Reroute nodes, CPU particle modules (`Integrate Motion`, `Radial Velocity`, `Normalize Age`), `CpuParticleEmitterInput`, mesh vertex/surface sampling, and runtime/engine SDK commonization. |
| [2026.11.155 Preview](releases/2026.11.155.md) | 2026-11-29 | Unified CPU/GPU stage I/O cards, dynamic custom attributes (64 CPU / unlimited GPU), GPU Inspector & quick search, Warmup & GPU Initial Burst, F-Curve Color Bar, and CPU/GPU Reroute. |
| [2026.11.138 Preview](releases/2026.11.138.md) | 2026-11-25 | `.lfxp`-only packages and live preview, parameter deltas, working reroutes and wire selection, breadcrumbs, Transform Parent input, and the MCP guide. |
| [2026.11.128 Preview](releases/2026.11.128.md) | 2026-11-24 | GPU Particle F-Curve, Particle Material / ProceduralMaterial, NormalMap & UV checkerboard preview, collapsed nested-node resize, and Unreal/Godot native build fixes. |
| [2026.11.123 Preview](releases/2026.11.123.md) | 2026-11-24 | Cascading right-click Add Node menus, Reroute wires, horizontal flow layout, F-Curve pan parity, Sphere Glow procedural group asset, and in-app update checker. |
| [2026.11.99 Preview](releases/2026.11.99.md) | 2026-11-24 | Multi-platform Unity/Godot binaries, Content Window & Resource Identity parity, Pause/Resume & GPU additive blend. |
| [2026.11.87 Preview](releases/2026.11.87.md) | 2026-11-23 | Flexible Plane authoring, bilingual search, GPU particle samples and SDK packaging. |
| [2026.11.72 Preview](releases/2026.11.72.md) | 2026-11-22 | Sprite editor animations for CPU/GPU particles, Unity camera submission and prepared/shared playback. |

Versioned Pages notes start with 2026.11.72. Earlier release notes and all downloads
remain available in [GitHub Releases](https://github.com/Libera-Works/LiberaFX/releases).
