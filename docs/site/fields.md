---
layout: bilingual
title: Fields (Now in Development)
lang: en
---

# Fields <span class="doc-badge doc-badge-dev">Now in Development</span>

> **Status: Now in Development** — Spatial & Vector **Fields** (volume forces, signed distance fields, turbulence/vortex fields, and reusable field samplers shared across CPU Particle, GPU Particle, and Fluid2D) are currently under active design and development.

## Planned Capabilities

- **Reusable Field Graphs**: Author spatial force and scalar fields once as independent nodes and connect them into **CPU Particle**, **GPU Particle**, and **Fluid2D** simulations.
- **Built-in Field Primitives**:
  - Gravity, Drag, Vortex, Point / Spline / Mesh Attraction (see [Issue #93](https://github.com/Libera-Works/LiberaFX/issues/93) for Particle Goal / Target)
  - 3D Curl Noise, Turbulence, Gradient Noise, and Flow Map fields
  - Falloff masks (Sphere, Box, Cone, Distance / Age curves)
- **What works today**:
  - Inside **GPU Particle** kernels, you can already use `Gradient Noise 3D`, `FBM`, `Turbulence`, `Curl Noise`, `Flow Map`, and `Ease` directly per particle.
  - Inside **Fluid2D**, you can already add built-in grid forces (`Acceleration`, `Noise`, `CurlNoise`, `Smoothstep`) and export generated velocity/density fields.

Fluids and flow-map textures that an effect reads itself are **Local Fields**: see [Local Field](local-field.md).

See [GPU Particle Authoring](gpu-particles.md), [CPU particles and emitters](cpu-particles.md), and [Fluid2D](fluid-2d.md) for features available right now.
