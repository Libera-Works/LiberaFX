---
name: liberafx-docs-sync
description: Keep LIBERA FX user documentation, node help, MCP tool descriptions and the bundled operator skill in step with the implementation. Use after every change to features, nodes, behavior, UI, formats or MCP tools (in the same change), and when asked to audit or re-read the documentation against the code.
---

# LIBERA FX documentation sync

Documentation is part of every feature. The editor ships `docs/site` as
`Docs/`, and AI clients read it through `libera_docs_list`,
`libera_docs_search` and `libera_docs_read` to explain features to users. A
stale page therefore misleads both people and AI. Writing style, screenshots,
Pages and release notes follow `liberafx-documentation`; this skill decides
**what** must change and **checks it against the code**.

## 1. After any change (same change, before it is called done)

Docs change in the same commit as the code. They appear under Pages `/dev/` (built from `main`, with an
"unreleased" banner) right away, and on the Pages root when the next release is published (#288). Never hold
documentation back on a separate branch to keep it off the root.

Map what changed to everything that describes it, and update all of them:

| What changed | Update |
| --- | --- |
| A node (added, renamed, ports, parameters, defaults, limits) | `Editor/Assets/Nodes/*.json` help text and `Editor/Assets/Translations/*.{en,ja}.json`; supplemental text in `Tools/Generate-NodeReference.py` when needed; the feature page that uses it |
| A feature, behavior or UI flow | Its feature page in `docs/site/` **and** `docs/site/ja/`; screenshots if the visible UI changed; `glossary.md` for new terms |
| A new feature with no page | A new page (EN + JA) and an entry in `docs/site/_data/navigation.json`; link it from the related pages |
| Samples | `Editor/Assets/Samples/Samples.json` (the text EN + JA, its pages, the picture), then the picture and the page Samples with `Tools/Write-SampleSheets.py` and `Tools/Write-SampleGallery.py` (its header has the commands; `--check` fails without); the pages and tutorials that name the sample; the sample list in `libera_create_particle_sample`'s description |
| An MCP tool (added, changed, removed) | The tool's `[Description]` text; the file of `Skills/liberafx-operator/references/` for that kind of work; `docs/site/mcp-guide.md` (EN + JA) |
| Concepts an AI operator needs (layers, names between graphs, placement, rendering rules) | `Skills/liberafx-operator/`: `SKILL.md` only for what every task needs or what breaks an effect when it is missed, else the matching `references/` file. Each rule once. Sizes and the table: `Skills/README.md` (#600) |
| Engine-side behavior or setup | `engine-integration.md`, `production-workflow.md`, the adapter's `USAGE.txt` |
| Something removed or replaced | Remove or rewrite every mention; do not leave "old" instructions that no longer work. Sweep with `liberafx-change-completeness` (old → new list, grep, delete the old UI and code) |
| Release | Release notes per `liberafx-documentation` |

### Site search is generated

The site search needs no manual upkeep. At build time Jekyll writes
`search.json` and `ja/search.json` from every staged page
(`docs/site/_includes/search-index.json`): one entry per h1–h5 heading with
its anchor and the section's whole text; node reference entries keep the
node name and description. So:

- New pages are indexed once they are in `navigation.json` (or are release
  notes). `index.md` is not indexed (cards only).
- A heading's search link is its anchor. Put a language-neutral
  `<a id="...">` (or `{#id}`) on headings other pages or the search should
  reach in both languages; an `<a id>` on the line right before a heading
  wins over the generated id.
- `assets/js/search.js` and the box in `_layouts/bilingual.html` read it;
  `Tools/Test-RenderedDocumentation.py` checks that both indexes exist, their
  anchors resolve and every page has the box.

Write EN and JA together. Keep the JA text natural Japanese, not a word-by-word
translation. Distinguish implemented, verified and not yet supported.

### Engine differences

Follow the `liberafx-engine-differences` skill
(`.agents/skills/liberafx-engine-differences/SKILL.md`). In short: works the
same in all three engines unless `docs/site/engine-differences.md` says
otherwise; real gaps are rows on that page only, never support or
verification sentences on feature pages.

## 2. Check claims against the code

Never copy claims from design notes or older pages. For each statement about
behavior, find where the code decides it:

- Nodes, ports, parameters, defaults: `Editor/Assets/Nodes/*.json`, `Editor/Assets/Enums/`,
  `Editor/Models/Graph/` (for example `GraphLayers.cs`, `TopologyLayer.cs`).
- Editor flows and labels: `Editor/Views/`, `Editor/ViewModels/`, `Editor/Assets/Translations/`.
  Quote the visible UI label in the user's language.
- Compilation and limits: `Converter/Cpu/`, `Core/Source/`.
- Engines: `Plugins/<Engine>/` and their `USAGE.txt`.
- Samples: `Editor/Assets/Samples/`, one `.lfxproj` each, which is the only source. `Unlisted/`: samples that only the chat tools offer. `Templates/`: what `libera_create_effect` and **New from template** fill in, and the two figures from a formula.
- MCP tools: `Editor/Services/Mcp/` (names, descriptions, what they actually write).

If a page and the code disagree, fix the page. If the code looks wrong, report
it to the user instead of documenting the bug as intended behavior.

## 3. Audit (when asked to re-read the documentation)

1. List every page in `docs/site/*.md` and `docs/site/ja/*.md`. Skip generated
   `node-reference.md` text (fix its sources instead) and files another session
   is editing (`git status`).
2. Split the pages among workers by topic so each file has one owner. Shared
   files (`navigation.json`, `glossary.md`, `index.md`) get a single owner who
   applies the others' requests at the end. `index.md` (EN and JA) is the
   hero and card grids only, with cards in `navigation.json` order: a new
   feature updates or adds a card, never an announcement section, a picture
   or a paragraph between the grids.
3. For each page: read EN and JA, check every claim (step 2), fix wrong or
   outdated text, remove instructions for removed features, and make EN and JA
   say the same thing.
4. Find gaps: compare node groups in `Editor/Assets/Nodes`, the root cards and
   samples with the pages and navigation. Every user-facing feature needs a
   page or a section that explains what it is for, how to use it and its
   limits. Write the missing ones.
5. Check the operator skill and the MCP tool descriptions with the same
   rigor.
6. Report per page: what was wrong, what changed, what is still unverified
   (for example engine behavior nobody ran), and any code bugs found.

## 4. Verify

- `python Tools/Test-DocumentationLinks.py` after editing `docs/` or README.
- `Tools/Test-RenderedDocumentation.py` on a Jekyll build when headings or
  navigation changed (it also checks the generated search indexes).
- `OperatorSkillTests` (`--operator-skill`) checks that every tool the operator
  skill names exists and that the bundled guides can be listed, searched and
  read. Run it when an MCP tool, the skill or the docs layout changed.
- Builds follow the repository rules; do not start engine builds for a
  documentation-only change.
