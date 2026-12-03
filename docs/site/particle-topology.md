---
title: Particle Topology & Ribbons
---

[Home](index.md) · [CPU particles](cpu-particles.md) · [Ribbons and trails](flexible-plane-draw.md)

# Particle Topology & Ribbons

**Particle Topology** defines how particles are connected into lines, trails, networks, or ribbons. Instead of forcing every particle to render only as an isolated billboard, you can build a **Topology DAG** inside a `CPU Particle` (or `GPU Particle`) container and bind any topology node to one or more **Ribbon** or **Sprite** renderers.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Authoring with Topology DAG

1. Inside **CPU Particle Flow**, click **Edit Topology DAG** on the **Topology** card (or add a **Ribbon** renderer via **+ Add Renderer**).
2. Add topology nodes (`Chain`, `Trail`, `Spatial`, `ShortestPath`, `NeighborPropagation`, `Filter`, `Merge`) and wire bottom output pins (`●`) to top input pins (`○`) to form a directed acyclic graph (DAG).
3. Select a **Ribbon** renderer card in the Flow view and choose which Topology node drives it in the Inspector.
4. Click empty space in the Flow view to inspect the container's overall parameters, or click a Topology/Renderer card to inspect only that card's settings.

---

## Topology Types & When to Use Them

### Chain (`Chain`)
Connects **currently alive particles** in sequential order (`particle 0 → particle 1 → particle 2 → ...`) into a continuous ribbon.

- **When to use it:**
  - Energy beams, tethers, or lasers spanning spawned control points
  - Lightning arcs or whips built from particles spawned over time
  - Any single continuous ribbon whose vertices are individual particles

### Trail (`Trail`)
Records **each particle's own position history** over time and builds an independent ribbon behind every moving particle.

- **Key parameters:**
  - `MaxParticles` (`1`–`1024`): Maximum number of simultaneous particle trails
  - `MaxPoints` (`2`–`4096`): Maximum history points stored per particle
  - `MinDistance`: Minimum movement distance before a new trail sample is recorded
- **When to use it:**
  - Sword/weapon slashes, missile smoke trails, comet/spark tails, projectile streaks
- **Tips for longer trails:**
  - Increase `MaxPoints` (e.g., `32`–`256+`, noting that higher point counts × particle counts increase vertex/CPU cost), adjust `MinDistance` to control sample spacing, and ensure particle `Life` is long enough to accumulate the trail.

### Spatial (`Spatial`: `Grid` / `Knn` / `Radius`)
Connects particles based on **3D spatial proximity** rather than spawn order.

- **Modes:**
  - `Knn`: Connects each particle to up to `MaxNeighbors` nearest neighbors within `Radius`
  - `Radius`: Connects all pairs within `Radius` (bounded by `MaxNeighbors` and `Budget`)
  - `Grid`: Uses uniform spatial cells (`CellSize`) for fast local neighborhood queries
- **When to use it:**
  - Plexus / constellation / sci-fi wireframe webs
  - Organic cell/crystal networks or electrical web discharges between floating particles

### ShortestPath (`ShortestPath`)
Computes **shortest paths** across an upstream spatial graph (`Spatial`) between start/target indices or endpoints (`MaxHops`, `MaxPaths`).

- **When to use it:**
  - Branching lightning bolts seeking a target through a noisy point cloud
  - Circuit-board / neural / energy routing paths hopping from particle to particle

### NeighborPropagation (`NeighborPropagation`)
Iteratively propagates and aggregates particle values across neighbor connections (`Radius`, `MaxNeighbors`, `Passes`, `Aggregate`, `BlendWeight`).

- **When to use it:**
  - Rippling energy pulses, shockwaves, or signal activation spreading across a connected `Spatial` network

### Filter (`Filter`) & Merge (`Merge`)
- **Filter:** Keeps only a subset of particles/edges matching the filter rule before passing them downstream.
- **Merge:** Combines multiple topology branches into a single downstream topology output.
- **When to use them:**
  - Combining a primary `Chain`/`Trail` with secondary `Spatial` arcs, or isolating subsets of particles for different renderers in the same system.

---

## Ribbon Renderer Settings

When a **Ribbon** renderer is bound to a Topology node, the Inspector provides:

### Ribbon Mode
- **Single:** Camera-facing billboard strip (twists around the ribbon tangent to face the active camera). Best for trails, smoke, and glowing streaks.
- **Cross:** Two perpendicular strips crossed along the ribbon axis. Best when the ribbon must keep volume from side/top angles without twisting toward the camera (e.g., stylized beams or blades).

### UV Mode
- **Stretch:** Maps `U` from `0.0` to `1.0` across the entire arc length of the ribbon.
- **Tile (Fixed Length):** Repeats `U` every `Tile Length (m)` world units (`u = distance / tileLength`), preventing texture stretching as the ribbon grows.
- **3-Slice (Length):** Reserves fixed world lengths at the start (`Head Length (m)` → `0..Head UV End`) and end (`Tail Length (m)` → `Tail UV Start..1`), while stretching the middle (`Head UV End..Tail UV Start`). Ideal for beams, lasers, and slashes with non-stretching head/tail caps.
- **3-Slice (Ratio):** Same 3-slice UV mapping using normalized length ratios (`Head Ratio` / `Tail Ratio` in `0..1`) instead of fixed meters.

### Curve Interpolation
- **Curve Interpolation (On/Off):** When enabled, subdivides segments between control points using Catmull-Rom spline interpolation (`Subdivisions`: `1`–`16`), smoothly interpolating position, width, color, and UVs.
- **When to use it:** Enable when `Trail` or `Chain` control points are sparse (`MinDistance` is large or particles are far apart) and you want smooth curved arcs instead of faceted corners.
