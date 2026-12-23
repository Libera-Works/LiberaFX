# The undo history in a project file (#417)

Status: built 2026-12-24. The settings are described for users in the [editor reference](../site/editor-reference.md#undo-history).

## Why

An undo entry is the whole graph after an edit, not the command that made it. A campfire built through MCP in 20 minutes had
1,951 entries and a project file of 426 MB; the graph itself is half a megabyte, and between two entries about 0.5 KB changed.

Commands are not stored instead: they would have to run the same way in every later version. A changed node is a result, and
reading it back needs no command.

## In memory

A new entry shares with the entry before it every node, wire list and child graph that says the same (`GraphSharing.Share`).
The states stay whole objects, so undo, branches, pins and names work as before; what an entry costs is what changed. The
in-memory budget counts it that way (`UndoRedoManager.EstimateBytes`). When an entry leaves, the ones after it are counted again,
because they keep what they shared with it.

As before, 200 old entries in a row become one compressed block, and the History panel shows it as one item.

## In the file

`History` holds the entries (id, parent, preferred child, name, branch, pin, and the place of the state) and the blocks:

| Part | Content |
|---|---|
| Current entry | Has no place: its state is the project's own graph |
| `Archives[]` | Up to 200 states each, one Brotli stream, base64 |
| `Recent: true` | A block that was only made to save the file: its entries are open again after loading |

In a block, each state is one kind byte (1 = whole, 0 = change), the length (4 bytes, little endian), a check value (8 bytes) and
UTF-8 JSON. A whole state stands at the start and after every 100 states. A change (`GraphChange`) has `settings`, `nodes` and
`wires`, each only when it differs. Nodes and wires are runs of the list before (`from`, `count`) and new parts. A changed node is
written whole, but its child graph has a change of its own.

The rest of the project file has no indentation any more, but a line for each property, node, wire and history entry. Version
control then still shows and merges single nodes.

There is one form only. Before it, each entry had its graph as text (`State`). Nothing reads that: a file with more than one such
entry opens with its graph and without its undo steps, and the status line, the log and the MCP answer say so. It does not count
as changed, so nothing writes it by itself, and it keeps the steps until somebody saves it. MCP does not save it over itself
without a change. A file with a single entry has nothing to leave out, because the current state is always the project's graph.

## Damage

The check value is the start of SHA-256 over the kind, the length, the check value before it (zero at a whole state) and the
bytes. An entry that does not pass is left out together with those built on it, up to the next whole state. When the compressed
stream itself breaks, the entries after that point in the block are left out. The entries before stay, and an entry whose parent
went follows the nearest one that is left: undo goes to the last good state. The editor says how many entries were left out. The
graph is never refused because of damage in its history, also when `History` is no history at all.

A save writes a complete new file beside the old one, puts it on the disk, and only then replaces the old one
(`WriteLocalFileAtomicallyAsync`).

Whether a state is a valid graph for this version is asked when undo reaches it, not when the project opens: asking 1,951 states
took 20 seconds. A state that is refused then leaves the history, the log says so, and undo goes on to the one before.

## What is saved

| Choice | `MaximumSavedEntries` | File |
|---|---|---|
| Save all (default) | 0 | Every entry |
| Last entries | N | The current entry, the start and the newest ones; the parents skip what is left out |
| Do not save | -1 | No `History` field |

The person's choice is in the editor's local settings. The project settings file can hold the same choice for everyone
(`"undoHistory": {"save": "all" | "last" | "none", "entries": N}`) and goes first, because one person who saves without history
removes it for all.

Everything that only needs the graph (conversion, Effect nodes, asset references, revision diff) reads a project without decoding
its history (`ProjectDocumentReader.LoadAsync(stream, withHistory: false)`).

## Measured

The campfire's 1,951 states, replayed in the editor and saved (`--undo-history-file <file of states>`, one PC, Release build,
2026-12-24):

| | Before | Now |
|---|---|---|
| Project file | 426 MB | 1.49 MB: graph 0.47, names and ids of the entries 0.55, states 0.49 |
| Without history | 2.3 MB (one state, the graph twice) | 0.47 MB |
| Entries kept with the 256 MB budget | another effect kept 450 of 3,900 | all 1,951; estimated 1.5 MB |
| Save | not measured | 0.05 to 0.09 s |
| Open | not measured | 0.25 to 0.31 s |

All 1,951 states came back identical. The bundled samples went from 45 MB to 9 MB, because each held its graph twice and indented.

## Not decided

Leaving the history out of an archive export, and a size limit for the file.
