# Documentation capture

The capture runners do not publish to GitHub Pages or upload their output.

## Regenerate editor and feature screenshots

To regenerate all headless editor and feature screenshots directly into
`docs/site/images/editor/` without manual copying, run:

```
python Tools/Update-DocumentationScreenshots.py
```

This builds `Tests/CommentImageSmokeTests.csproj` into an isolated temporary
scratch directory, runs each capture suite with its own fresh, empty
`LIBERAFX_DATA_ROOT`, copies the generated PNGs into `docs/site/images/editor/`,
checks for unreferenced images (pass `--remove-unreferenced` to prune them), and
runs `python Tools/Test-DocumentationLinks.py`.

Before a release, take only what is out of date. The pictures are made once, in a new folder, and the documentation stays as it is:

```
python Tools/Update-DocumentationScreenshots.py --compare <new folder>
python Tools/Update-DocumentationScreenshots.py --take <that folder> root-cards-en root-cards-ja
```

`--compare` names the pictures that differ, the most different first, and writes `comparison.html` with the old picture, the new one
and their difference. It also names pictures that no suite makes any more. A difference is no reason by itself: look at each picture,
and read whether the text beside it is still right. `--take` copies only the pictures that you name. This needs Pillow.

You can also invoke individual capture flags on `CommentImageSmokeTests` from the
repository root with a fresh, empty `LIBERAFX_DATA_ROOT` and a new absolute
output directory:

- `--editor-documentation <newdir>` (also the overview screens drawn from samples: `root-cards` and
  `draw-stack` from ReferenceExplosion, `local-field` from FieldParentExplosion, `render-targets-flow`
  from DistortionShockwave)
- `--cpu-particle-documentation <newdir>`
- `--gpu-documentation <newdir>`
- `--ribbon-documentation <newdir>`
- `--point-set-documentation <newdir>`
- `--fluid-2d-documentation <newdir>`
- `--procedural-documentation <newdir>`
- `--noise-documentation <newdir>` (every kind of the Noise card, for `noises.md`; no screens). `--noise-card` fails when a stored
  picture is not what the noise draws today
- `--feature-documentation <newdir>` (what single tests draw, under the names of the pages: `draw-lines`, `emit-from-shape`,
  `emit-from-shape-reason`, `point-set-shape-cards`, `text-curves`, `formula-field`; `revision-history` of a small Git repository,
  so `git` must be installed; and `readme-fireworks-en` and `readme-chat-en` of the README, where a test adapter plays back the conversation)
- `--all-documentation <newdir>` (runs all nine suites into one new directory)

`Tests/DocumentationPicture.cs` holds what every capture needs. `Ready` waits until transitions have ended, shows the data folder
as `%LOCALAPPDATA%`, and **fails when a visible text still has a folder of the PC or the name of its account**. `Fit` makes the
window as high as a Flow. The editor suite starts each language with an empty data folder and a new window, so the English and the
Japanese picture show the same state. Panes that need an engine, a game or a model (Content, Debug, Profiler, Live Game, AI Chat) are
shown unconnected, and their pages say so; do not invent measurements for them.

Look at each new picture before you commit it: nothing cut off, nothing empty, both languages alike.

## Private documentation capture

On Windows, the guarded capture script starts an existing editor build with
fresh settings, opens an approved bundled sample over loopback MCP and saves
only that graph's PNG and metadata to a new local directory:

```
python Tools/Capture-PrivateDocumentation.py --editor-exe C:/isolated/LiberaFx.exe --output-directory C:/isolated/docs-capture --sample SolarSystem.lfxproj
```

Use the same display scaling when comparing captures. Review the image and
metadata before copying an approved image into documentation.

Start a dedicated editor with an **absolute isolated** `LIBERAFX_DATA_ROOT` and
`LIBERAFX_MCP_DEBUG=1`. Keep real user documents/settings out of that session.
Use the same language, theme, window dimensions and display scaling each time.
Connect to its authenticated loopback MCP endpoint using the bundled operator
skill; never put the token into documentation or logs.

Open an unchanged bundled `Fireworks.lfxproj` or `SolarSystem.lfxproj` using `libera_graph_open_project`, and return to the
root graph. `libera_graph_capture_documentation(sample, frameAll: true)` returns:

- A PNG of **only the active graph viewport**, not other panes/windows/apps.
- Sample SHA-256, language, actual theme, dimensions, zoom, offsets and graph state.
- An explicit `enginePlaybackVerified: false`.

The tool rejects other documents, edited sample graphs, nested scopes and
non-isolated sessions. It reuses the bounded graph capture path, writes no files,
and does not change graph/history. Framing is an explicit viewport-only option.
Save returned images into an explicitly chosen private documentation image
directory through the authorized client. This task does not generate or claim
screenshots when the editor has not actually been run.

Update the relevant Markdown alongside the feature, review wording against
actual metadata/behavior and check all local links/image files exist. A graph
capture does not replace Unity/Unreal playback screenshots: obtain those through
their guarded engine verification paths after permission to launch the engines.
Do not capture private user projects/assets or attach logs/source automatically.

For window or panel screenshots, capture only windows owned by an isolated
editor process. Use a bundled sample or a throwaway graph. Crop to the tool
being explained and review the pixels for local paths, private endpoints,
credentials, invites, and other identifying details before adding images to
the Pages allowlist. Do not copy the isolated app-data directory into the site.

Run `python Tools/Test-DocumentationLinks.py` to check local
Markdown/image targets without fetching external URLs. This detects missing
files and paths outside the repository; it does not certify external URLs or
heading anchors.

Before any future Pages deployment, explicitly approve the exact documents and
images, exclude internal/source/user content, then separately approve push,
public deployment and verification of the deployed pages. Local staging is not
publication.
