# Adversarial Review Protocol

The adversarial reviewer challenges findings; it does not defend the code by default.

For every proposed finding, answer:

1. **Evidence:** Does the cited code prove the behavior?
2. **Reachability:** Can a supported execution path reach it?
3. **Preconditions:** Are the stated input/state/configuration assumptions valid?
4. **Mitigation:** Does another layer validate, normalize, synchronize, or reject the case?
5. **Intent:** Could this be a deliberate and documented trade-off?
6. **Impact:** Is the consequence real and proportionate to the severity?
7. **Fix safety:** Could the suggested correction break another backend, engine, or lifecycle contract?
8. **Testability:** What minimal test would confirm or falsify the claim?

Possible verdicts:
- upheld
- upheld with revised scope/severity
- downgraded to risk/open question
- rejected (with reason)

Do not silently discard a finding. Preserve the original claim and record the challenge verdict and evidence in the synthesis report.

Also challenge the review itself:
- Which major paths were not inspected?
- Which assumptions came from documentation rather than code?
- Which conclusions depend on unavailable engine/GPU execution?
- Did reviewers over-focus on recent changes and miss older contracts?
- Did any proposed cleanup weaken a valid invariant?
