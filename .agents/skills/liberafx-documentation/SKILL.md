---
name: liberafx-documentation
description: Write or review LIBERA FX user documentation, versioned GitHub Pages release notes, tutorials, README copy, and editor or engine screenshots.
---

# LIBERA FX documentation

## Choose the destination

- Keep the root README a short English landing page: logo, one-line message, a real editor screenshot in the default colour scheme with the graph prominent, and essential links. Put product explanations and operating instructions on the documentation site.
- Draft documentation in `docs/`. Start with `docs/README.md` and the relevant topic. Keep the existing language of the target document unless the user requests a translation.
- For a tutorial, lead with what the reader will make, then list prerequisites, exact steps using the visible UI labels, and what success looks like. Use a bundled sample rather than requiring users to edit a working project.
- Organize public navigation as: start, then the seven domains in this order: **Particle, Attribute, Field, Topology, Constraint, Procedural, Renderer**; then coming from another tool, create, integrate, reference, help. The first page shows the domains as one card each ("Domains", directly after Getting Started) with small links to their pages (`doc-card-links`), in the same order as the navigation. Fluid belongs to Field; the page of Renderer is `draw.md` (#468, user, 2026-12-24).
- **Domain and feature names are the same English words on the Japanese pages** (user, 2026-12-24, #468): card titles, navigation, small links and running text say Particle, Renderer, Point Set, Draw Order. The Japanese sentence below a title says in plain words what it is. A tutorial or a list has a Japanese title (ノイズの一覧, ノードで炎を描く). Settings and nodes keep the names that the editor shows in Japanese.
- **Renderer** means the domain or a renderer card. For Forward+, URP, Deferred or Compatibility write "the engine's renderer" (エンジンのレンダラー).
- The overview page of a domain is for designers (`field.md` is the pattern): a picture from everyday life, a table from the wish to the feature, for each feature what it does, when to use it, what you see when a setting is small or large, one tip and a link. No internals; those go to pages for programmers.
- Each domain has one overview: `particle.md`, `attribute.md`, `field.md`, `topology.md`, `constraint.md`, `procedural.md`, `draw.md`. The title of its card on the first page and the entry "Overview" of the navigation lead there; the older pages are the details. Do not write the same text in both. Check each "small / large" by playing it or in the formula.
- Name pages and navigation entries plainly after the feature (Topology, Constraint, Fluid, Render Target); examples of what a feature is good for go inside the page, never in its title or in brackets after it (#229). Show editor UI with real screenshots, never as text diagrams in code blocks. Keep `docs/site/_data/navigation.json` as the reviewed bilingual page allowlist; use `Tools/Stage-Documentation.py` to stage it. Preserve existing URLs and heading anchors when reorganizing.
- Keep beginner tutorials separate from SDK internals and historical migration notes. Name the documented release in the shared layout, review both languages, and caption screenshots with the relevant controls and expected result. Verify rendered local links, anchors and the generated search indexes (`search.json`, `ja/search.json`; see `liberafx-docs-sync`) with `Tools/Test-RenderedDocumentation.py`.

## How LIBERA FX describes itself (decided with the user 2026-12-14, #198)

- **Position:** LIBERA FX is a standalone authoring tool (DCC) for real-time VFX, independent of any game engine. Effects are built as node graphs, not for one engine.
- **Engines:** the Unreal Engine, Unity and Godot plugins are the runtime's official **reference implementations**. Users can use them as they are, write their own plugin on the same runtime, or integrate another engine ([custom-engine](../../../docs/site/custom-engine.md)). Do not write "a tool for Unity/Unreal/Godot" or call the engines the product's target; say "plays in", "runtime plugins", "reference implementations".
- **Promise:** an effect means the same in every engine and is drawn with that engine's own materials and lighting; you see it as it looks in the engine while you work.
- **Lead with the value, not a feature list.** In an opening sentence or summary, say what the reader gets. Leave names a newcomer cannot know yet (Point Set, World Field, Topology, Render Graph …) to the cards and topic pages that explain them.
- **Write what differs from what the reader expects, not how the internals meet the expectation.** A user expects one component/node to play one effect; explaining that per-draw scene components are not created only makes them wonder whether the opposite was possible. Internal submission paths, batching and buffers belong in design notes or the adapter's `USAGE.txt`, not user pages, unless they change what the user must do.
- The domains (Attribute, Field, Topology, Constraint, geometry, drawing) are parts you connect; when describing what something can do, prefer "connect these to get that" over listing nodes.

## Versioned release notes

For every release/prerelease, write dedicated English and Japanese notes under
`docs/site/releases/<version>.md` and `docs/site/ja/releases/<version>.md` with
`release_version: "<version>"` frontmatter. Base them on the actual published
GitHub release, date and source revision. Include its exact download link,
changes, update requirements and verified environments/limits, plus a link back
to `../release-notes.md`. Add the version newest first to
`docs/site/releases/versions.json` and both release indexes. Keep past versions;
do not use a generic “current update” page. Clearly label later corrections.

Release delivery includes publishing these notes with the session's existing
authorization and checking the Documentation workflow/deployment. Run
`Tools/Stage-ReleaseNotes.py <fresh-stage>` locally; CI uses its
`--verify-rendered` mode to check the index and language links. Publishing the
release rebuilds Pages, and the root moves to the new tag; the notes reach the
root when their commit lands on `main`, because the root takes the notes the tag
does not have from `main`. Report the
version-specific Pages URL, not just the GitHub release URL. If deployment
cannot finish, explicitly report it as pending.

## Verify the claims

1. Check current code, bundled samples and the relevant engine adapter's `USAGE.txt`; distinguish implemented, verified and not yet tested. Do not copy support claims from design notes without checking the implementation.
2. Engine support: write nothing when all three engines behave the same. Real gaps (not supported, not verified, limited) go only in `docs/site/engine-differences.md` (EN + JA), never as sentences on feature pages; follow `.agents/skills/liberafx-engine-differences/SKILL.md`.
3. Name the editor OS, engine version, rendering backend or package type when that limits the evidence. Compilation, transfer, scene application and actual engine rendering are different outcomes.
4. Keep version terminology precise: distribution build numbers, native ABI, and file formats are independent.
5. Run `python Tools/Test-DocumentationLinks.py` after editing README or `docs/`. It checks local Markdown and HTML links and images, not external URLs or heading anchors. Review the rendered result for image legibility and accessibility.

## Capture real screens

- Follow `docs/documentation-capture.md`. Use an existing editor build unless the user has authorized a build, and use an isolated absolute `LIBERAFX_DATA_ROOT`. Use the default colour scheme (LiberaFX - Smoky Quartz), record the language, and frame the graph so it is readable at page width.
- Regenerate the editor screenshots headlessly with `python Tools/Update-DocumentationScreenshots.py` (or with the test binary directly into a scratch folder, run from the repository root with a fresh, empty `LIBERAFX_DATA_ROOT`; a reused data root keeps an earlier theme):
  - `--editor-documentation <newdir>`: new document root cards, the CpuFountain workspace and Effect Graph, the overview screens of samples (root cards and Draw Stack of ReferenceExplosion, Local Field screen of FieldParentExplosion, Target cards of DistortionShockwave), the docked tools, the work panes, startup, search, crash reports and the Settings pages, as `<name>-en.png` and `<name>-ja.png`. A pane or page that no document shows is opened, but gets no picture (name `null` in the capture).
  - `--cpu-particle-documentation`, `--gpu-documentation`, `--ribbon-documentation`, `--point-set-documentation`, `--fluid-2d-documentation`, `--procedural-documentation <newdir>`: the feature pages' graph shots (or `--all-documentation <newdir>` for all nine suites); `--noise-documentation`: the pictures of `noises.md`; `--feature-documentation`: pictures that single tests draw, the revision history, and the README's Fireworks and AI Chat. Never copy a picture by hand: give it a capture. The captures fail when a folder or account name of the PC is visible (`Tests/DocumentationPicture.cs`).
  - Before a release: `--compare <new folder>` lists the pictures that are out of date and changes nothing; look at each in its `comparison.html`, then `--take <that folder> <name>...`.
  - Editor images live in `docs/site/images/editor` with `-en`/`-ja` suffixes; English pages use `-en`, `docs/site/ja/` pages use `-ja`.
  - The capture reads samples from the repository's `Editor/Assets/Samples`, not the copy in the build output. If a sample's layout looks wrong, fix the sample's project file and take the picture again rather than retouching the image.
- Prefer the scoped capture tool for allowlisted, unmodified samples. For full-window capture, capture only the isolated LIBERA FX window. Never capture other apps, private projects, credentials, or logs.
- If an engine result is needed, obtain approval to launch the engine and use a dedicated test project. Capture what the engine actually renders, not a graph view or generated mockup. A matching editor and engine image should show the same sample and be labeled separately.
- Store reviewed images needed by documentation under `docs/images/`. Keep raw captures, diagnostics and session settings outside the repository. Use descriptive alt text. A screenshot proves only what it visibly shows.

## Prepare for Pages without publishing

- Keep site copy independent of the private repository: use site-local links and assets, and check links again against the staged site layout.
- Publish from an explicit allowlist of reviewed public documents and images, never the repository root or all of `docs/` by default. Exclude source, internal handoff notes, private URLs, logs and user data.
- Drafting is not publication. Get explicit approval for the public contents and deployment before enabling Pages or deploying. Do not change repository visibility or push unless explicitly requested.

## Two published versions (decided with the user 2026-12-17, #288)

- The Pages root is built from the latest release tag, so it matches what users downloaded; `/dev/` is built from `main` with an "unreleased" banner on every page, for reviewing and for people building from source.
- Keep writing docs in the same commit as the code (`liberafx-docs-sync`): they appear under `/dev/` at once and at the root when a release is tagged. Never move documentation work to a separate branch to hold it back.
- **How it is built** (`.github/workflows/pages.yml`, `Tools/Stage-DocumentationVersion.py`): every trigger (push to `main`, a published release, manual run with an optional `release_tag`, PRs without deploying) rebuilds both versions into one Pages artifact. The root comes from the newest published release, pre-releases included. The frame always comes from `main`: `_config.yml`, the layout, includes, CSS, search script and the staging and checking scripts. The content comes from the tag: pages, `navigation.json`, images, and the node reference, written by the tag's own `Tools/Generate-NodeReference.py` from the tag's `Assets`. The release-notes index comes from `main`, and so do the notes of versions the tag does not have yet, because a release's notes are committed after its tag.
- **Marks**: `/dev/` pages carry the EN/JA unreleased banner and `<meta name="robots" content="noindex">`. Root pages show `v<version>` and a link to `/dev/`. The single cross-version link per page has `class="version-switch"` and leads to the other version's home in the same language; every other local link must stay inside its own version. `Tools/Test-RenderedDocumentation.py --base … --channel release|dev --other-base …` checks this. There is no sitemap; a `robots.txt` under a project path does nothing, so noindex is the mechanism.
- **Checks**: generic checks (layout, languages, links, anchors, search, release-note navigation) run on both versions. Content checks (named screenshots, anchors on particular pages, the top page's download line) run on `/dev/` only, because the tag passed its own when it was released.
- **When an old tag no longer fits the current scripts or frame**: the job fails, nothing deploys, and the live site stays as it was. Fix it in `main` with a compatibility path that covers the latest release tag, and remove that path at the next release: only the latest tag is ever built (`version-policy`). Never move documentation to another branch to work around it.
- **Local check of both versions**: stage the root with `python Tools/Stage-DocumentationVersion.py <fresh>/root --channel release --content-root <worktree of the tag> --version <tag>` and `/dev/` with `... <fresh>/dev --channel dev`, render each with Jekyll, and run the same `Test-RenderedDocumentation.py` and `Stage-ReleaseNotes.py --verify-rendered` commands as the workflow. In Git Bash set `MSYS_NO_PATHCONV=1`, so `/LiberaFX/...` arguments are not rewritten to Windows paths. Jekyll is not installed on the development machine. A portable Ruby with Jekyll 3.10 (the version `github-pages` uses) works when installed under the test workspace: install `jekyll --ignore-dependencies` plus its pure-Ruby dependencies, leaving out `em-websocket`, which needs a compiler. Then build through a small script that puts the gems' `lib` folders on `$LOAD_PATH` and calls `Jekyll::Commands::Build.process`.
