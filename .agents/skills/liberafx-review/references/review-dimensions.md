# Review Dimensions

Use this as a checklist, not as a requirement to invent a finding in every category.

## 1. Architecture and responsibility boundaries

- Are Core, editor, compiler, runtime, backend, and engine adapter responsibilities explicit?
- Does engine-independent code depend on engine-specific types or lifecycle assumptions?
- Are engine-specific responsibilities duplicated in Core, or are shared semantics fragmented across adapters?
- Are schemas, compiled packages, and runtime contracts versioned and validated coherently?
- Are dependency directions stable? Are there cycles or hidden global dependencies?
- Are abstractions based on demonstrated commonality, or are they premature/generalized beyond real requirements?
- Can new engines and backends implement the same contract without semantic guesswork?

## 2. Data model and semantic composition

Inspect the meaning and ownership of each major data type. Ask:
- What does an element represent?
- What is its identity and scope?
- Who creates, mutates, consumes, and destroys it?
- Is ordering stable and documented?
- Are units, coordinate spaces, domains, and sampling rules explicit?
- Are conversions lossy or ambiguous?
- Do composed systems preserve the meaning of their inputs?

Do not conflate:
- particle parent/child ancestry with arbitrary particle relations
- topology relations with spatial proximity queries
- topology with physics or constraints
- point/primitive attributes with every possible geometry domain
- spatial Fields with topology graphs
- Goal targets with the Point Set that may supply target data
- render graph contracts with simulation state
- control-flow signals with general-purpose event payloads

These distinctions are orientation only; verify the current design.

## 3. Runtime execution and scheduling

- Is execution order deterministic where required?
- Are producer/consumer dependencies explicit?
- Are current-frame and previous-frame reads distinguished?
- Are cycles detected or intentionally handled?
- Are substeps, iterations, frame deltas, and fixed/variable time semantics consistent?
- Are newborn, dead, paused, reset, seek, and replay states defined?
- Are simulation and rendering capture points ordered correctly?
- Are errors surfaced instead of silently ignored?

## 4. CPU/GPU/backend consistency

- Compare semantics, not superficial code similarity.
- Compare initialization, defaults, units, precision, clamping, invalid values, and boundary behavior.
- Compare identity, slot reuse, ordering, atomics, reductions, and race assumptions.
- Compare timing: pre-update/post-update, frame boundaries, substeps, and iterations.
- Compare resource lifetime, barriers, synchronization, and producer/consumer visibility.
- Distinguish unsupported capabilities from accidental divergence.
- Check whether diagnostics accurately describe backend limitations.

## 5. Engine integration

- What is owned by LIBERA FX and what is owned by the engine?
- Who resolves assets, materials, meshes, textures, buffers, and device resources?
- Are engine object lifetimes and handles safely represented?
- Are resource transfers, overrides, revocation, and live updates deterministic?
- Are engine adapters interpreting a shared semantic package or reimplementing semantics?
- Are thread affinity, render-thread restrictions, device loss, and teardown handled?
- Do engine-specific tests exercise actual engine execution, or only serialization/editor behavior?

## 6. Reliability and error handling

- Validate malformed, missing, stale, unsupported, and out-of-range inputs.
- Check NaN, infinity, zero, negative values, overflow, and precision loss.
- Ensure failure paths preserve valid state and release resources.
- Avoid silent fallback that changes semantics without diagnostics.
- Check diagnostics for actionable context and correct severity.
- Look for partial initialization and teardown races.

## 7. Performance and scalability

- Identify algorithmic complexity and worst-case input sizes.
- Check allocation frequency, sorting, hashing, buffer growth, synchronization, and readback.
- Check capacity limits and overflow/drop behavior.
- Ensure performance counters measure the intended work.
- Ask for all four phases of a speed claim: first use, further start, settled state, end.
- Distinguish theoretical scaling concerns from measured bottlenecks.
- Check that fallback behavior is bounded and observable.

## 8. Editor and authoring experience

- Do editor validation and runtime validation agree?
- Are serialized assets stable, deterministic, and migration-safe?
- Can users understand unsupported combinations and runtime failures?
- Are graph/node contracts discoverable and accurately represented?
- Are previews and editor-only paths clearly separated from runtime semantics?
- Do live transfer and override workflows preserve expected instance behavior?

## 9. Extensibility and composability

- What must change to add a new node, attribute, Field provider, topology operation, constraint, renderer, backend, or engine?
- Are extension points explicit and narrow?
- Does a feature require unrelated layers to know its implementation details?
- Can systems compose through shared data contracts without hidden coupling?
- Are plugin/custom evaluator boundaries validated and sandboxed appropriately?
- Are limits, versioning, serialization, diagnostics, and tests extended consistently?

## 10. Documentation and implementation truth

- Does documentation match code?
- Are statuses such as implemented, planned, partial, and tested accurate?
- Are examples executable and current?
- Do tests cover the documented contract rather than merely implementation details?
- Are generated docs or schemas stale?
