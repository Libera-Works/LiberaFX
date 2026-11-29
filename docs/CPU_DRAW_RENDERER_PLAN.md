# CPU Particle Draw / Renderer Stack Redesign Plan

## Goal
Align `CPU Particle` rendering with the same explicit, zero-hidden-override philosophy used in `Spawn` and `Update`:
1. No fixed `Procedural Material` pin cluttering every `CPU Particle` container by default.
2. No inspector parameters silently ignored when an external material/texture is connected.
3. Lay the foundation for a Niagara-style multi-renderer stack inside `CPU Particle` (`Sprite`, `Sprite Animation`, `Ribbon`, `Mesh` renderers), where each renderer explicitly pulls inputs via `Particle Input*` boundary nodes.

---

## Phase 1: `Particle Input Material` & Explicit `CpuParticleSpriteDraw.material` Pin
- **Add `CpuParticleInputMaterial` (`7c7e1000-2521-4bdb-b8a0-210000000063`)**:
  - Boundary node (`ProceduralModel`/`ProceduralMaterial` pattern, matching `CpuParticleInputMesh`).
  - When placed inside a `CPU Particle` container, dynamically exposes a `ProceduralMaterial` input pin on the outer `CPU Particle` container.
- **Update `CpuParticle.json`**:
  - Remove the fixed `proceduralMaterial` input port from `CPU Particle` (keep fallback in `CpuParticleCompilation.Draws` for legacy saved graphs).
- **Update `CpuParticleSpriteDraw.json`**:
  - Add `inputPorts: [{ "id": "material", "name": "Material", "portType": "ProceduralMaterial", "category": "Parameter" }]`.
- **Update `CpuParticleSchema.cs` & `CpuParticleCompilation.cs`**:
  - Allow `CpuParticleInputMaterial` inside `CPU Particle` container's root graph and allow wiring `CpuParticleInputMaterial -> CpuParticleSpriteDraw.material`.
  - Resolve `proceduralMaterial` in `CpuParticleCompilation.Draws` from the connected `CpuParticleInputMaterial` outer pin (with fallback to legacy `proceduralMaterial` pin).
- **Update `ParticleSamples.cs` & tests**:
  - Migrate `CpuRadial` / `CpuFountain` / `CpuMeshSurface` and compilation tests to use `CpuParticleInputMaterial -> CpuParticleSpriteDraw.material`.

## Phase 2: `CpuParticleSpriteDraw` Inspector & Node Card Cleanup
- **Hide/disable overridden parameters**:
  - When `CpuParticleSpriteDraw.material` is connected, hide `textureSource` and `assetPath` in the inspector (they are overridden by the connected material) and show a clear status note on the node card.
- **Unify `Animation Mode` (`None` / `Flipbook` / `Sprite Editor`)**:
  - Eliminate conflicting `spriteAnimationEnabled` + `flipbookEnabled` checkboxes in the inspector / UI presentation.
- **Node Card Summary**:
  - Display a concise summary on `CpuParticleSpriteDraw` (`Material Pin` / `White` / `Radial Glow` / `Flipbook CxR` / `Sprite Editor`).

## Phase 3: Multi-Renderer Stack
- **3a (Completed)**: Allow multiple `CpuParticleSpriteDraw` nodes inside one `CPU Particle` container (`>= 1` Draws per system, each independently Solo/Mute toggleable, emitting multiple entries in `cpuParticles` sharing `system.Id`).
- **3b (Future Engine Renderers)**: Add `CpuParticleRibbonDraw` and `CpuParticleMeshDraw` alongside `CpuParticleSpriteDraw` when Unity/Unreal/Godot engine renderers are added.
