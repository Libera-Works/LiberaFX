# LIBERA FX Domain Guide (Non-authoritative)

This document provides vocabulary and historical design context to help reviewers ask better questions. It is not a specification. The current repository is authoritative. If the implementation or current docs differ, report the discrepancy and follow the current evidence.

## Product intent

LIBERA FX aims to be an engine-independent real-time VFX DCC. It is not intended to own a separate preview renderer or become a replacement game engine. Rendering, engine resource resolution, and runtime integration are delegated to host engines where appropriate. Verify this boundary in the current implementation.

## Major concepts to distinguish

- **Particle:** simulation element/state. Inspect identity, slot allocation, spawn/update/death, and CPU/GPU layout.
- **Topology:** relations, ordering, paths, branches, or graph structure among elements. Do not assume it is a tree; inspect supported graph semantics.
- **Point Set:** typed tabular data over element domains with attributes. Inspect actual domains, built-ins, routes, attribute typing, and sampling behavior.
- **Field:** spatially sampled data with semantics, value type, units, coordinate space, domain, time, and provider/backend. Do not reduce it to collision volumes.
- **Constraint:** a condition applied to particle behavior, often bound to relationships or anchors. Keep definition, binding, parameters, solver, scheduling, and lifecycle conceptually distinct when the implementation does.
- **Goal:** target state or position. A Point Set may supply targets, but the target concept and source data are separate responsibilities.
- **Curve:** curve data/operations; inspect actual representation and consumers.
- **Renderer / Render Graph:** renderer-specific output contracts and graph evaluation. Do not assume render graph output is simulation state.
- **Signal:** explicit control-flow or event pulse semantics where implemented. Do not assume it is a general event bus with arbitrary payloads.

## Important distinctions

- Particle ancestry is not the same as arbitrary topology.
- Topology relationships are not spatial-neighbor queries.
- Topology is not itself a physics solver.
- Point Set attribute domains are not automatically a universal geometry model.
- Field sampling and topology traversal are separate concepts that may compose.
- Engine material internals are not generally available as arbitrary shader data unless the engine exposes a supported path.
- Screen/deferred-buffer observations are limited to what the relevant rendering path actually exposes.

## Review implications

For each system, establish current truth:
1. Is it implemented, partially implemented, planned, or only documented?
2. Which backends and engines support it?
3. Which execution paths are real and tested?
4. What is the data ownership and lifetime?
5. What are the semantic guarantees and known limitations?

Do not copy historical limits, feature lists, issue numbers, or implementation claims into a report without rechecking the current source.
