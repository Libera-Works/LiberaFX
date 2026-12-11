---
name: liberafx-review
description: Perform evidence-driven, independent, architecture-aware code reviews of the LIBERA FX repository. Use when asked to review LIBERA FX, a commit, branch, subsystem, implementation, or the repository as a whole. Review only; do not modify source files.
---

# LIBERA FX Review

## Mission

Conduct rigorous, reproducible reviews of LIBERA FX as an engine-independent real-time VFX DCC. Evaluate the current repository state from source evidence, not from prior conversational claims or assumptions.

The goal is to find consequential defects and architectural risks while protecting valid existing design decisions. Do not manufacture findings to make a review look thorough.

## Non-negotiable rules

1. **Inspect the current checkout.** Record repository root, branch, HEAD commit, working-tree status, and requested review target before analysis.
2. **Treat source as authority.** Documentation expresses intent; implementation, tests, build configuration, and engine adapters establish what is actually present. Compare them and report discrepancies.
3. **Do not inherit conclusions.** Prior reviews, issue descriptions, commit messages, and AI-generated summaries are leads only. Re-verify every claim against current code.
4. **Do not modify the repository.** Do not edit source, tests, documentation, project settings, or generated files. Do not create commits, branches, or pull requests. Write reports only to a user-designated output location; otherwise return them in the response.
5. **Never claim unperformed verification.** Distinguish inspected, built, tested, executed in-engine, and not verified. Do not infer runtime success from compilation or test names.
6. **Prove findings.** Every actionable finding must identify evidence, affected path/symbol, trigger conditions, actual impact, and a plausible correction or investigation.
7. **Separate facts from hypotheses.** Label uncertainty explicitly. Do not report a possible concern as a confirmed defect.
8. **Trace end-to-end paths.** Follow data from authoring/editor through schema/compiler/package/runtime/backend/engine integration and tests where applicable.
9. **Protect invariants.** Identify sound contracts and design decisions that should not be casually simplified or broken.
10. **Prefer high signal.** Report the smallest set of well-supported, consequential findings. Include meaningful clean areas and coverage limitations.

## Review modes

Select the narrowest mode that fully addresses the request:

- `full`: repository architecture and cross-system review, using all review dimensions.
- `change`: review a commit, PR, or working-tree diff, then inspect surrounding code and downstream callers.
- `subsystem`: deep review of a named subsystem plus its interfaces and consumers.
- `consistency`: CPU/GPU/engine behavioral parity and backend contract review.
- `qa`: tests, CI, verification quality, and missing coverage.
- `design`: architecture, data model, extensibility, and system boundaries.

If the user does not specify a mode, infer it from the request. For a full review, use all dimensions in `references/review-dimensions.md`.

## Required workflow

### Phase 0 — Establish review scope

- Run `scripts/review-preflight.sh` (bash) or `scripts/review-preflight.ps1` (PowerShell 7+) from the repository to capture the state below in one step.
- Inspect `git status --short --branch`, `git rev-parse HEAD`, branch name, and relevant diff/base range.
- Record whether the checkout is dirty and whether uncommitted changes are included.
- Confirm the requested target: HEAD, commit range, branch, PR, or named subsystem.
- If the target cannot be identified safely, ask one concise clarification.
- Do not assume the default branch is the target.

### Phase 1 — Build a repository map

Inspect top-level directories, solution/project/build files, CI workflows, tests, and architecture documentation. Identify:
- authoring/editor layer
- schemas and graph/model layer
- compiler and package formats
- shared runtime and execution contracts
- CPU and GPU implementations
- engine-specific adapters and resource ownership
- test layers and CI jobs

Use `references/liberafx-domain-guide.md` as orientation, not as a substitute for current source inspection. Update your mental model when code differs.

### Phase 2 — Trace important contracts

For each in-scope feature, trace at least:
1. authoring representation and validation
2. compilation/lowering and serialized representation
3. runtime data layout and lifecycle
4. CPU/GPU execution path, if supported
5. engine integration and resource/synchronization path
6. tests and CI coverage

Do not stop at declarations, node metadata, documentation, or test names. Inspect the actual implementation and callers.

### Phase 3 — Analyze independently

Apply the relevant dimensions in `references/review-dimensions.md`. For full reviews, inspect all dimensions. Look especially for:
- semantic mismatches across layers/backends
- implicit assumptions and undocumented invariants
- identity, ownership, lifetime, ordering, synchronization, and invalidation
- partial implementations presented as complete
- untested failure paths and false confidence from shallow tests
- abstractions that either leak engine details into Core or over-generalize prematurely

### Phase 4 — Verify findings

For each candidate finding:
- Re-read the exact code and relevant callers.
- Determine whether a guard, invariant, test, or downstream layer already handles it.
- Establish a concrete trigger condition.
- Check whether the behavior is reachable in the stated configuration.
- Consider counterexamples and alternative interpretations.
- Downgrade or remove findings that cannot be substantiated.

Run targeted tests/builds only when available, relevant, and safe. Respect repository instructions. Do not run destructive, network-dependent, or expensive operations without authorization. Record exact commands and outcomes.

### Phase 5 — Adversarial pass

Challenge the candidate findings:
- Is this definitely wrong, or merely unfamiliar?
- Does the design intentionally choose this trade-off?
- Is the cited path actually reachable?
- Does another layer normalize or validate the input?
- Is the proposed fix consistent with CPU/GPU and engine contracts?
- Could the fix introduce a regression elsewhere?
- Is the severity proportional to evidence and impact?

A separate agent may perform this pass when available, but the review must still include an explicit adversarial check. Do not let the adversarial pass silently erase a valid finding; record disagreements and their evidence.

### Phase 6 — Synthesize and report

Use `templates/review-report.md`. Group findings by root cause where useful. Avoid duplicate reports for one underlying defect. Separate:
- confirmed defects
- likely defects needing targeted confirmation
- architectural risks
- test/verification gaps
- optional improvements

Include review scope, inspected paths, commands and verification status, findings, protected invariants, and limitations.

## Severity rubric

- **P0 — Critical:** demonstrated data corruption, security boundary failure, unrecoverable project/runtime damage, or widespread crash/blocker in a supported path.
- **P1 — High:** reachable correctness failure, major CPU/GPU/engine semantic divergence, lifecycle/resource defect, or architectural contract violation with substantial impact.
- **P2 — Medium:** bounded correctness issue, significant reliability/performance/scalability risk, or maintainability problem likely to cause defects.
- **P3 — Low:** localized robustness, clarity, diagnostics, or nonessential maintainability improvement.

Severity is based on demonstrated impact and reachability, not how sophisticated the code looks. Do not use P0/P1 for speculative future concerns.

## Confidence labels

- **Confirmed:** directly established by source plus a clear execution path, test, or reproducible result.
- **High:** strong code evidence and a credible trigger, but runtime confirmation is unavailable.
- **Medium:** plausible issue; one or more key assumptions remain unverified.
- **Low:** exploratory concern. Usually omit from the main findings and list as an open question instead.

## Finding format

Each finding must contain:
- ID and title
- severity and confidence
- affected commit/configuration
- file path and symbol/line range where available
- evidence and execution path
- precise trigger/preconditions
- actual or expected impact
- recommended correction or next verification
- regression tests that would prove the fix

Do not invent line numbers. If line numbers are unavailable, cite symbols and paths.

## LIBERA FX architectural lens

LIBERA FX is intended to be an engine-independent real-time VFX DCC, not another engine-specific particle editor. Evaluate whether:
- authoring semantics remain in engine-independent layers where appropriate
- engines retain responsibilities that genuinely require engine APIs, resource resolution, and execution integration
- runtime/resource ownership is explicit rather than accidentally duplicated
- shared semantics are consistent across CPU, GPU, and supported engines
- data systems compose without conflating distinct concepts

Do not assume every proposed feature is implemented. The domain guide is deliberately non-authoritative and may be stale.

## Output discipline

- Be candid, specific, and concise.
- Do not praise without technical evidence.
- Do not recommend a rewrite when a bounded correction is sufficient.
- Do not treat every difference between backends as a bug; determine whether it is an intentional capability difference or a semantic mismatch.
- Do not make code changes unless the user explicitly starts a separate implementation task.
- If the repository is too large to inspect exhaustively, state the sampling strategy and unreviewed areas.

## References

Load only the reference files needed for the selected review mode:
- `references/review-dimensions.md`
- `references/liberafx-domain-guide.md`
- `references/cross-backend-checklist.md`
- `references/lifecycle-checklist.md`
- `references/testing-checklist.md`
- `references/adversarial-review.md`
- `templates/review-report.md`
