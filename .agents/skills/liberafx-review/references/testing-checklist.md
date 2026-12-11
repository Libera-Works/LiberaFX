# Testing and Verification Checklist

## Test quality

For each relevant test, inspect:
- actual code path reached
- input setup and meaningful edge cases
- assertions and expected values
- whether the assertion can fail for the target defect
- whether mocks bypass the behavior under review
- whether test is included in CI
- whether it runs on the relevant platform/backend

A test's name or existence is not evidence that a behavior is covered.

## Test layers

Identify and distinguish:
- unit tests
- compiler/schema tests
- package serialization tests
- native runtime tests
- CPU/GPU parity tests
- engine integration tests
- editor/MCP workflow tests
- performance/stress tests
- end-to-end tests

Do not treat one layer as a substitute for another.

## High-value cases

- defaults and malformed inputs
- boundary values and capacity limits
- NaN/Inf and overflow
- empty/singleton/max-sized inputs
- spawn/death/reuse
- frame boundaries and substeps
- deterministic ordering
- reset/replay/seek
- asynchronous completion and cancellation
- resource teardown and reload
- unsupported backend/engine combinations
- regression tests for every confirmed finding

## Verification reporting

Use exact statuses:
- **Inspected:** source was read; no execution implied.
- **Built:** named build command completed successfully.
- **Tested:** named test command completed successfully.
- **Runtime-verified:** behavior executed in the actual runtime/backend.
- **Engine-verified:** behavior executed in the named host engine.
- **Not verified:** no direct evidence.

Record command, environment if known, exit status, and relevant output. Never say “all tests pass” if only a subset ran.
