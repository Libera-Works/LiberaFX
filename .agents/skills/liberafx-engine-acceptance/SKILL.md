---
name: liberafx-engine-acceptance
description: Verify LIBERA FX behavior in a real standalone package, desktop Live Preview, or Live Game host; reproduce engine bindings, frame output, and reconnect behavior.
---

# LIBERA FX engine acceptance

- Choose the path under test: standalone compiled `.lfxp`, desktop Live Preview, or Live Game debugging. Evidence from one path does not certify another. Check the adapter's `USAGE.txt` and the feature-specific docs before choosing inputs.
- Observe authorization for builds, tests, and engine launches separately. Use an isolated test project, an absolute `LIBERAFX_DATA_ROOT` for the desktop editor, and synthetic or approved sample assets. Use short paths on Windows and never alter the user's running project or settings.
- Start with a converter-produced fixture from a small saved graph. First isolate package loading and game I/O with an observable output; then add the specific mesh, material, texture, pose, or GPU binding the test needs. Use explicit project-scoped bindings rather than assuming a same-named asset will resolve.
- Check the boundary being claimed: compiled, transferred, accepted by the host, applied to the scene, or visibly rendered. For rendering, use a real graphics device, not NullRHI or headless substitutes. When possible, capture two known states and a negative control (for example, movement followed by disappearance after invalidation). See `docs/skeletal-pose-source.md` for a framebuffer example and `docs/gpu-backends.md` for backend-specific checks.
- For transport regressions, use isolated endpoints, pin the test certificate and bound every wait. Verify a fresh connection, an incremental edit, and resynchronization after reconnect when those behaviors are in scope. Release the ports and stop only processes you started.
- Record engine version, OS, graphics backend, sample, and the strongest observation for each path. Mark unavailable platforms and skipped stages plainly. Keep raw captures and diagnostics local unless explicitly approved for sharing.
