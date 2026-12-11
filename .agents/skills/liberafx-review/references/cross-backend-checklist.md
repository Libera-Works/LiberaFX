# Cross-Backend and Engine Consistency Checklist

Use this when a feature has CPU, GPU, or multiple engine paths.

## Semantic comparison

Create a matrix with rows for observable behaviors and columns for each implementation. Include only backends that currently exist.

Compare:
- input defaults and validation
- units and coordinate spaces
- initialization and first-frame behavior
- spawn and newborn handling
- update order and frame timing
- substep/iteration semantics
- invalid values: NaN, infinity, negative, zero, overflow
- clamping and fallback behavior
- identity and ordering
- capacity exhaustion and drop/truncation behavior
- deletion, reuse, reset, seek, replay
- output capture and renderer visibility
- diagnostics and unsupported combinations

## Timing questions

For every state captured or consumed, ask:
- Is it captured before or after Update?
- Is it captured before or after prediction/integration?
- Does substep zero differ from later substeps?
- Does the CPU execute one pass while GPU executes multiple kernels?
- Are buffers read from the intended frame?
- Are barriers and synchronization sufficient?
- Does a finish/finalize pass process inactive or unbound elements?

## Identity questions

- Is identity stable across compaction and slot reuse?
- Is an index mistaken for a persistent ID?
- Can a stale partner/handle point to a new occupant?
- Is a generation counter or scope boundary required?
- Are ID maps rebuilt at a safe time?
- Are ordering and tie-breaks deterministic?

## Resource questions

- Who allocates and frees each resource?
- Which layer owns descriptors, buffers, textures, and engine objects?
- Can an async task outlive the resource it uses?
- Is device/engine teardown safe?
- Are CPU readbacks avoided or explicitly justified?
- Are resource declarations and actual use consistent?

## Reporting

A difference is not automatically a bug. Classify it as:
- intentional capability difference, correctly diagnosed
- intentional semantic difference, documented and surfaced
- accidental semantic divergence
- insufficient evidence / needs runtime validation

For each divergence, state the observable consequence and the configuration needed to reproduce it.
