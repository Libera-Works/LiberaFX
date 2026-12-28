# Bundled operator skill

`liberafx-operator/` teaches an AI client to operate LIBERA FX through
MCP. It is not a source-code development skill. The editor build and publish
outputs include this directory so instructions travel with the matching API.
Keep the skill in English; conversations may use the user's preferred language.

| File | What belongs there |
|---|---|
| `SKILL.md` | What every task needs, and each rule that breaks an effect when it is missed. A client reads it in full each time: at most 12,000 characters. At its end, the table *task → file to read first*. |
| `references/<name>.md` | One window or one kind of work, read only when a task needs it: at most 15,000 characters. A new file needs a line in the table. |

Every rule stands in one place; the other files link to it. A client that has only
`SKILL.md` reads the references through `libera_docs_read` (page
`operator-skill/references/<name>`).

The skill explains how a document is organized (Effect, World Field, World Topology
and Attribute graphs, names and tags between them, Owner Matrix placement,
Render Graphs and materials), which MCP tools to use for each task, and how to
verify engine playback. Every `libera_*` / `gpu_*` tool it names in backticks
must exist, every reference must be in the table, and every link must lead
somewhere; `OperatorSkillTests` checks this, the sizes and repeated sentences.
It includes a node-optimization workflow: compare current compiler output,
preserve appearance and gameplay semantics, edit through supported MCP tools,
and verify runtime evidence. The read-only `libera_graph_analyze_optimization`
reports export savings without editing the graph or claiming frame timings.

## Install or update

In the editor's **MCP connection** window:

1. Copy the bundled skill path if the AI client supports adding a skill file.
   Prefer the whole folder where the client takes one.
2. Alternatively, enter an absolute **skills directory** supported by your
   client. The installer creates its `liberafx-operator` subdirectory; do not
   enter that final subdirectory yourself.
3. Click **Install / update**. Existing identical files are left unchanged.
   Different existing files are not replaced unless you explicitly enable
   replacement. Replacement keeps the previous files in one uniquely named
   `backup-...` folder in the same directory, with the ending `.backup`, so that no client
   takes them for a skill. When a newer skill no longer has a file that the
   installer once wrote, the file goes there too. `.installed-files.json` lists what
   the installer wrote; every other file in the folder is yours and is never touched.
4. Reload skills or restart the AI client as required by that client.

For Copilot CLI, project skill directories include `.github/skills`,
`.agents/skills` and `.claude/skills`. Its documented file installation command
is also available, for example:

```powershell
copilot skill add --project "C:\Apps\LiberaFx\Skills\liberafx-operator\SKILL.md"
```

For another client, use its documented skills directory or skill import
workflow; not every client automatically discovers the same locations.
If that installs only `SKILL.md`, the client reads the rest through MCP.
The editor installer writes only this skill, never client settings, MCP
credentials or unrelated skills. Nothing is installed into a user profile
automatically. After upgrading the editor, explicitly update the installed copy.

Configure the authenticated MCP connection separately using the endpoint and
token displayed by the editor. Do not put credentials in any skill file.
