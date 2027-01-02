---
title: Connect an MCP client
---

# Connect an MCP client

> **Audience:** Technical Artists & AI Tooling Users — connect an MCP client to inspect docs, edit graphs, and check Live Previews.

LIBERA FX exposes its active authoring graph through a local Model Context Protocol (MCP) server. An MCP client can inspect and edit the graph; this is separate from the engine's Live Preview connection. Keep the editor open with the document you intend to work on active.

## Connect safely

The default Streamable HTTP endpoint is:

```text
http://127.0.0.1:8765/mcp
```

The server binds to loopback only. Run the MCP client on the same computer as LIBERA FX; another machine or a remote/cloud client cannot reach this endpoint through the editor's network listener. Every request must include the `X-LiberaFx-Token` header. Browser-origin requests are blocked.

1. In LIBERA FX, choose **Window → MCP connection...**. The **MCP Connection** panel displays the active **Streamable HTTP endpoint** and the `X-LiberaFx-Token`.
2. Select **Show token**, then use the adjacent **Copy** button. **Copy connection settings** copies the address and the token together, as the entry that most clients take (`mcpServers`): paste it into the client's own settings file on this computer. Treat the token like a password: do not paste it into a chat, source file, shared configuration, or log. A new editor launch creates a new token.
3. If you need a different port, open **Edit → Settings... → Servers**, change **MCP port**, then press the disk button (**Save server settings**). Changes take effect after restarting LIBERA FX. Re-open **Window → MCP connection...** and use the endpoint shown there.
4. The same panel contains the **AI operator skill** card. **Bundled SKILL.md** shows the included skill (`Skills/liberafx-operator/SKILL.md` in the editor folder). Enter your AI client's skills directory (an absolute path; a `liberafx-operator` subfolder is added) and select **Install / update**. This installs the whole folder: `SKILL.md`, which the client reads for every task, and `references/` with one file for each kind of work (ribbons, fluids, materials and so on), which it reads only when it needs them. Turn on **Replace existing files and keep a backup** to update an older copy: the files that change go into a `backup-...` folder beside them, and your own files stay. Reload the client's skills afterwards. The skill teaches an AI how an effect is organized (root cards, names between graphs, Owner Matrix placement, renderers and materials) and how to verify results; it does not replace MCP authentication.

Japanese UI labels are **ウィンドウ → MCP 接続...**, **トークンを表示**, **コピー**, **編集 → 設定... → サーバー**, **MCP ポート**, **サーバー設定を保存**, **同梱 SKILL.md**, **AI 操作用スキル**, and **導入 / 更新**.

![Server settings panel showing MCP port configuration](images/editor/settings-servers-en.png)

## Let the AI read these guides

The editor ships this documentation (English and Japanese) in its `Docs` folder, matching the installed version. An MCP client can read it with three read-only tools, so it can explain a feature from the guide instead of from memory:

| Tool | What it does |
| --- | --- |
| `libera_docs_list` | Lists the bundled pages with their titles and section headings (`language`: `en` or `ja`), and the files of the operator skill (`operatorSkill`). |
| `libera_docs_search` | Finds sections that contain all the given words, with a short snippet. |
| `libera_docs_read` | Returns one page as Markdown, or only one `section` of it. |

Ask, for example, "What is a Point Set? Read the guide first." The operator skill tells the client to search and read the guide, check node definitions with `libera_graph_list_node_types`, and say when the guide and the editor disagree. Only pages bundled with the editor can be read; the tools never open other files.

A client that has only the skill's `SKILL.md` reads the other files of the skill in the same way: `libera_docs_read` with the page `operator-skill/references/graph-editing`, for example. They are in English.

## What the tools can do

![MCP AI assistant workflow: natural language prompt -> local MCP server -> editable .lfxproj graph -> engine Live Preview](images/diagrams/mcp-ai-workflow.png)

The tool list comes from the editor; a client discovers it with `tools/list`, and each tool's description says what it is for. To keep that list short, a long explanation is not in it: a description that ends in `Help: libera_tool_help.` has more, and `libera_tool_help` with the name of the tool returns all of it. Answers are short as well: values that are not set are left out, and of a graph inside a node `libera_graph_read` lists only the nodes (`childGraphs: true` for all of it). A call with an unknown, missing or wrongly typed argument changes nothing; the answer names the argument, what was expected and the nearest known name. The tools fall into these groups:

| Group | Tools | Notes |
| --- | --- | --- |
| Documents | `libera_graph_status`, `libera_graph_open_project`, `libera_graph_save_project`, `libera_files_upgrade` | Open or save a `.lfxproj` by absolute path without the file dialogs. Saving over an existing file needs `overwrite: true`. `libera_files_upgrade` [converts files of an earlier version](batch-conversion.md#upgrade); it only looks unless `write: true`. This version has nothing to convert yet. |
| Read the graph | `libera_graph_read`, `libera_graph_list_node_types`, `libera_graph_describe_node_ports`, `libera_graph_list_enums`, `libera_graph_describe_group`, `libera_graph_describe_spawnable`, `libera_graph_describe_runtime_outputs`, `libera_spawnable_runtime_capabilities`, `libera_graph_particle_capabilities` | Read-only. Node types, ports, parameters and defaults come from the installed definitions. The type list shows only the types usable in the active graph (`usableHere`, `places`; `usableHereOnly: false` for all), and creating a type that is not usable there is refused. |
| Navigate | `libera_graph_enter`, `libera_graph_up` | Enter or leave a group, Spawnable Group or a root card's graph (World Field, World Topology, Attribute). |
| Edit | `libera_graph_create_node`, `libera_graph_connect_nodes`, `libera_graph_disconnect_nodes`, `libera_graph_set_parameter`, `libera_graph_set_node_type`, `libera_graph_rename_node`, `libera_graph_move_node`, `libera_graph_delete_node`, `libera_graph_replace_unknown_node`, `libera_graph_apply_plan`, `libera_graph_divide`, `libera_graph_insert_reroute`, `libera_graph_remove_reroute`, `libera_graph_set_code` | `libera_graph_set_code` writes the whole text of a [Code node](code-node.md), or makes one; with a mistake in the text nothing changes, and the answer names each mistake with its line. `libera_graph_create_node` takes the `name` and the values (`parameters`) of the new node. `libera_graph_apply_plan` adds several nodes and wires in one call. `parameters` gives a new node its values, and `changes` sets values of nodes that are there already. It is all or nothing: one wrong value, and nothing changes; the answer names every wrong value. One undo step takes all of it back. With `blocks` it divides the graph into comment frames, one for each task, with a title and a text; values between blocks go by Named Reroute. A plan of 40 nodes or more needs blocks. |
| Undo and Redo | `libera_graph_undo`, `libera_graph_redo` | Step the document's history one edit at a time, including edits made at another graph level. |
| Groups and time | `libera_graph_move_into_group`, `libera_graph_expose_parameter`, `libera_graph_expose_curves`, `libera_graph_configure_group_item`, `libera_graph_set_group_instance_value`, `libera_graph_reset_group_instance_value`, `libera_graph_set_group_places`, `libera_graph_set_curve`, `libera_graph_set_signal_keys`, `libera_graph_list_modules`, `libera_graph_insert_module` | Standard modules such as **World CPU Particle** are inserted as linked instances. |
| Layout | `libera_graph_preview_layout`, `libera_graph_apply_layout` | Preview a tidy left-to-right layout for chosen nodes, then apply it. |
| Comments | `libera_comment_set_figure` | Draw a [figure in a comment](editor-reference.md#comment-figures): the assistant gives lines, points, arrows, words and formulas of x as data, and LIBERA FX draws them. One undo step; a wrong formula changes nothing. |
| Draw order | `libera_draw_order`, `libera_draw_order_move`, `libera_draw_order_groups` | Read the Draw Stack (scopes, Sort Groups, renderer cards in draw order), move a renderer inside its scope and Target, and add, rename, reorder or remove Sort Groups. Each edit is one undo step ([Draw order](draw-order.md)). |
| Quality and LOD | `libera_quality_lod`, `libera_quality_settings` | Read and edit the effect's LOD distances (presets or custom), hysteresis and transition (the LOD Fade window), and each row's membership per quality tier (draws, renderer cards and Spawnable Groups; a row draws only where the rows above it draw) and per Feature Level (action `featureLevel`); read and edit the project's tier names, default tier, LOD presets and LOD transition (effects without their own use it); the optional budget (the effect's group, priority and When over budget; the project's budget groups) ([Quality and LOD](quality-lod.md)). |
| Target renderers | `libera_target_renderers`, `libera_graph_not_drawn` | Read or choose the renderers that the project is made for, each with its Feature Level (LIBERA FX's own scale), what it can draw and what nobody has checked yet ([What each renderer can draw](engine-differences.md#renderers)). `libera_graph_not_drawn` lists the nodes of the active effect that one of them does not draw, with the path, the reason and what happens. |
| Render view | `libera_render_view`, `libera_render_view_set` | Read the Render View of the effect root and each Spawnable Group, and set one (default Game) as one undo step ([Render view](render-graph.md#render-view)). |
| Preview range | `libera_preview_range` | Read the preview time range: Auto (play until the effect ends, then start over; the measured length, or endless) or the range saved in the project. Set `auto`, or `custom` with start and end in seconds, as one undo step ([Preview range](editor-reference.md#preview-range)). |
| Preview motion | `libera_preview_motion` | Read or set how the engine previews move the effect's owner: `stationary`, `circle` / `sphere` (radius, speed), `drag` (the motion pad; `dragX`/`dragY`/`dragZ` move the owner now) `path` (points, speed, loop or ping-pong, face along the path), `scatter` (1-64 copies at random places in a box, random turn, seed; re-drawn every loop) or `graph` (the Motion graph; `graphNodeId` is the node to enter; `asGraph` turns circle, sphere or scatter into one). Saved in the project, one undo step per change ([Preview motion](editor-reference.md#preview-motion)). |
| Spray of water | `libera_add_spray` | Give a Fluid 3D with water spray, as **Add spray** in its menu does: Event Points in the Attribute Graph and a **Particle** card on the GPU whose drops fall and end in the water. With `foam: true` it is **Add foam**: patches that lie on the water. One undo step ([Spray of water](point-sets.md#spray-of-water), [Foam of water](point-sets.md#foam-of-water)). |
| Preview pictures | `libera_preview_pictures` | Look at a short effect: a connected engine draws it at the times you give (default 0, 0.03, 0.07, 0.1, 0.2, 0.3 s) and the pictures come back as one sheet. The seed and the camera are fixed, so with `compare: true` the pictures of the call before stand above the new ones. The preview in the engine is not disturbed. See [Engine differences](engine-differences.md). |
| Write pictures | `libera_write_pictures` | Write a Fluid 2D, a Fluid 3D or a Procedural Texture of the open effect as pictures that follow each other: one PNG sheet of tiles or one PNG for each frame, with transparency. A connected engine draws a fluid alone (default 64 frames in 2 seconds); the editor draws a texture itself (default 15 frames in 1 second and an empty tile for dark frames). `folder` is required each time, a full path; nothing is imported into an engine. The other settings stay with the card, so `nodeId`, `folder` and `replace` write a changed card again. The answer gives a brightness (multiply the sprite's color by it) and `spriteData` for a Sprite renderer; `openInSpriteEditor` opens the sheet. See [Engine differences](engine-differences.md). |
| Effect nodes | `libera_effect_node_add`, `libera_effect_node_status`, `libera_effect_node_update` | Place an Effect node that plays another `.lfxproj` inside the active effect, list Effect nodes with their file, whether it is missing and whether it changed, and read the files again now or Make Unique one (the project saves only the reference; [Effect nodes](groups.md#effect-nodes)). |
| Seed | `libera_seed` | Read or set where the effect's random numbers come from, as one undo step: `fixed` with a seed (0 to 4294967295; default, 0), `shared` (the game's next seed) or `trulyRandom` ([looks that repeat, looks that vary](time-and-determinism.md#seeds)). |
| Game tags | `libera_game_tags` | Read the effect root's Game Tags, or set them (comma or new-line separated free text; an empty string clears them) as one undo step. Game tags are the team's rules, separate from effect tags ([Game tags and time](game-tags.md)). |
| Fixed step | `libera_fixed_step` | Read the effect's fixed-step simulation, or set its rate (off, 30, 60, 120 Hz) and max steps per frame, as one undo step ([Fixed step](time-and-determinism.md#fixed-step)). |
| Render Graph orientation | `libera_render_graph_orientation` | List what drives a renderer's orientation pins. To change it, place and wire nodes or a bundled group in the Render Graph ([Which way it faces](render-graph.md#which-way-it-faces)). |
| Points of a file | `libera_point_file` | Read an OBJ, PLY, glTF or FBX into a [Point File](point-sets.md#point-files) node, or read its file again. A new OBJ or PLY needs `up`, `front` and `metresPerUnit`, because the file does not say them; a glTF or an FBX does not. `pointsFrom` `surface` with `count` and `seed` spreads points evenly over the faces of a model, `inside` through the inside of a closed one. `values` chooses the other numbers of the file that become attributes. Returns the counts, the size in metres, the values with their types, and what was not read. |
| Bake | `libera_field_bake` | Bake a Simulation Field node (its Bake Seconds from 0 s) into the node and turn Play Baked on; `clear` removes the bake. For an SDF Field node, bake its shapes or mesh file into a distance grid (Source = Baked). For a Flow Map Field node, bake its Bake from World Field into `Baked/<node>.png` and set its Scale. For a Point Set Output node, freeze the set as built at 0 s and turn Use Frozen on. |
| Vertex Animation | `libera_vertex_animation` | Read an animated `.glb` into a [Vertex Animation](vertex-animation.md) node, or a `.glb` with its finished `.exr` textures, or read the files again; choose the animation, the loop, the start and the frames a second. Returns the animations of the file, the frames and the size in metres. |
| Connect | `libera_graph_particle_connect` | List, add, move and remove the [Topology and Constraint cards](constraints.md#connect) of a **Particle** card (CPU or GPU), and repair a Constraint whose links are not above it. |
| Samples | `libera_create_particle_sample`, `libera_create_game_effect`, `libera_create_effect_sample` | Append a working sample to the open document. |
| GPU particles & fluids | `gpu_describe`, `gpu_create_particle`, `gpu_read_program`, `gpu_apply_plan`, `gpu_compile`, `gpu_export_source`, `gpu_export_bundle`, `gpu_open_workspace`, `gpu_runtime_status` | `gpu_create_particle` places a **Particle** card with **Runs on** set to **GPU**, and `libera_graph_*` edits its graphs or switches **Runs on**. `gpu_read_program`, `gpu_compile`, `gpu_export_source` and `gpu_export_bundle` inspect or export what the compiler makes from it (read-only); `gpu_apply_plan` and `gpu_open_workspace` are for **Fluid 2D** and **Fluid 3D**. Compiling does not run anything on the GPU. |
| Compile and optimize | `libera_graph_compile`, `libera_graph_compile_spawnable`, `libera_graph_analyze_optimization` | Validate the graph and measure export size without changing it. |
| Engine assets and drawing | `libera_assets_search`, `libera_asset_folders`, `libera_asset_details`, `libera_asset_thumbnail`, `libera_asset_metadata_search`, `libera_asset_metadata_set`, `libera_render_create_model`, `libera_render_create_sprite`, `libera_render_assign_asset`, `libera_render_status`, `libera_target_engines` | Need a connected engine that offers asset browsing. Metadata is stored by LIBERA FX and never edits engine assets. Assets are recorded per engine for the effect's target engines ([Engine resources per engine](production-workflow.md#engine-resources)). |
| Library assets | `libera_library_assets` | Animations many effects share (#227; `kind=sprite`): `list` (each library animation with its revision, lock and the renderers that use it), `save` (save a node's sprite animation as a new library animation and use it), `link` / `unlink` (use an existing one / keep a local copy), `lock` / `unlock`. `kind=points` (#215) does the same for Point Set libraries: `save` turns a Point Set Output's source nodes into a library, `link` points an External Points card at a library's Point Set with `load=hard` (in the package) or `soft` (exported as a `.lfxpts` file per library output, or inside the effect's `.lfxbundle`; the engine binds it to the effect's slot and can swap in any library with the same output and point kind that stores every built-in column the effect reads), `unlink` makes the card local again. Files live in the Group library directory. |
| Shared Point Sets | `libera_shared_point_names` | The project's registry of shared Point Set names (#201): `list` (each name with the External Points cards that read it), `set` (add or replace a name or a group, with its attributes as `Size:Float, Tint:Float3`), `remove` (refused while effects read it unless `confirm=true`). The list is saved in the project's Project settings file. |
| Project settings file | `libera_project_settings_file` | The full path of the file that holds the render target slots, the shared names, the material parameters, the project's `owner` name and the node packs it does not use (#216). `owner` sets that name, the first part of the full names the project gives out (`studio.params/Glow`); it stays once something uses it. `nodePack` with `useNodePack` switches a [pack of GPU nodes](node-packs.md#own-gpu-nodes) on or off, as **Settings > Project > Node Packs** does. `mathPrecision` (`fast` or `exact`) sets the [precision of Sin, Pow and the like](scalar-math-nodes.md#precision). Omit `path` to read it (`file` in use, `shared`, `nodePacks` with the packs found, the counts); pass a full path to point the project at a team share or a file in a repository (the lists are read again from it), or `""` for the local default, which nobody else sees. See [Shared names](point-sets.md#shared-points). |
| Material parameters | `libera_material_parameters` | The [material parameters](material-parameters.md) engine materials read per particle: LIBERA FX's own, and the project's (at most 32): `list`, `append` (a name, its meaning, what x, y, z and w hold, default values; `owner` when the project has none yet), `retire`. The list only grows, so numbers never change. Write the shader files afterwards with the converter's [`parameters` command](batch-conversion.md#material-parameters). |
| Global Game I/O | `libera_global_game_io` | The project's [inputs and outputs that all effects share](game-io.md#global-game-io): `list` (each entry with the effects that use it), `set` (without `id` a new entry: name, kind, type, initial value, note; with `id` it changes what is given), `remove` (needs `confirm=true` while effects use it). A card uses an entry with `libera_graph_set_parameter`: `scope` = `Global`, then `name`. |
| Dependencies | `libera_dependencies` | Ask the project dependency graph (every effect in the open effects' folders and the group library, unopened files included): `depends_on`, `depended_by`, `impact` (what a delete or rename breaks), `checks` (reads nothing publishes, wrong category, near-miss tags, read loops) or `vertices`. Vertices are keyed by identity (`effect:<assetId>`, `channel:fields:Wind`, ...). `incomplete: true` means a file could not be read, so an empty answer proves nothing. See [Who reads what](fields.md#dependencies). |
| Missing assets | `libera_missing_assets`, `libera_missing_assets_reassign` | List the asset references the effect cannot find (local files that are gone, engine paths a connected engine does not have; `check: true` asks the engines now) with every place that uses them, and reassign one place or every use of a path in one undoable edit. See [An asset shows "Missing asset"](troubleshooting.md#missing-asset). |
| Preview | `libera_preview_clients`, `libera_preview_reconnect`, `libera_preview_playback`, `libera_preview_telemetry`, `libera_preview_watch_values`, `libera_preview_profile_control` | Control the shared Timeline and read what connected engines report (`libera_preview_clients` includes each engine's `statistics` of the previewed effect, such as dropped valued signal firings, and the warning the editor shows). |
| Calculations of a picture | `libera_picture_cost` | Read what the Inspector says about a Procedural Texture or Material: about how many times the calculations of a material that only shows a texture, the nodes with the largest parts, and what would make it less ([What a picture costs](procedural-resources.md#what-a-picture-costs)). It is a count, no time. |
| Limits and costs | `libera_limits`, `libera_statistics` | List every limit with its class (temporary limit, feature not available yet, real constraint), and run the open effect on the editor's runtime for a few seconds to read its CPU time, particles, memory, counters with their limits, which CPU particle stages left the fast batch path and why, and whether a Spawnable Group's instances advanced together on several threads or one after another and why ([Limits and costs](limits-and-costs.md)). For each **Particle** card on the GPU in a Spawnable Group it says whether the engines run its instances together, one dispatch per step, or per instance and why (`gpuBatch`; [GPU children](limits-and-costs.md#gpu-children)). With `profilePath` (a `.lfxprofile`) it plays under that profile's budget and says whether the effect would be hidden or stopped and which limit it is over ([Quality and LOD](quality-lod.md#budget)). It also times the effect's CPU side on this machine on 1 thread and on several, with where the time goes (`cpuCost`; the timeline pauses while it runs; [CPU on this machine](limits-and-costs.md#cpu-on-this-machine)). |
| Documentation | `libera_docs_list`, `libera_docs_search`, `libera_docs_read` | See above. |

## AI Chat inside the editor

**Window → AI Chat** uses the same server with a smaller set of tools: reading and editing the active graph (`libera_graph_read`, node types and ports, `libera_graph_create_node`, `libera_graph_connect_nodes`, `libera_graph_set_parameter`, `libera_graph_apply_plan`, `libera_graph_enter` / `libera_graph_up`, layout and others) and the three documentation tools. Read-only tools, including `libera_docs_list`, `libera_docs_search` and `libera_docs_read`, run without asking. Every tool that changes the graph or the editing level asks for your confirmation first. Opening and saving files, Undo/Redo, samples, assets and preview control are not available in the chat; use the editor itself or an external MCP client.

## Client configuration examples

Use the URL and token currently shown in the editor. Replace the default port if you changed it. Client config formats differ; the examples below use current Streamable HTTP entries and never include a real token.

### GitHub Copilot CLI or VS Code Copilot

For the Copilot CLI user configuration, use `$COPILOT_HOME/mcp-config.json` (or `~/.copilot/mcp-config.json` when `COPILOT_HOME` is unset). Copilot in VS Code also supports the portable `mcpServers` format through its MCP server configuration UI or supported configuration file:

```json
{
  "mcpServers": {
    "liberafx": {
      "type": "http",
      "url": "http://127.0.0.1:8765/mcp",
      "headers": {
        "X-LiberaFx-Token": "${LIBERAFX_MCP_TOKEN}"
      }
    }
  }
}
```

Set `LIBERAFX_MCP_TOKEN` in the local environment used to launch the client, using the value copied from the editor. Do not commit a token or a user-specific secret-bearing config. See the [Copilot MCP configuration reference](https://code.visualstudio.com/docs/agents/reference/mcp-configuration) for configuration locations and current client options.

### Claude Code

A project-scoped `.mcp.json` can use an HTTP entry with a custom header:

```json
{
  "mcpServers": {
    "liberafx": {
      "type": "http",
      "url": "http://127.0.0.1:8765/mcp",
      "headers": {
        "X-LiberaFx-Token": "REPLACE_WITH_TOKEN_LOCALLY"
      }
    }
  }
}
```

Replace the placeholder locally. Because the token changes when the editor restarts, keep this entry in an untracked local config or a user-scoped configuration; do not commit it to a shared project file. See [Claude Code's MCP guide](https://code.claude.com/docs/en/mcp) for its current configuration methods.

## Example conversations

These examples show the intent, not fixed node names or IDs. Ask the client to inspect the active graph and catalog first; it should use the exact node kinds, GUIDs and pin IDs returned by LIBERA FX.

### Make a simple effect graph

> **You:** Inspect the active graph and available node types. Propose a small timed pulse effect, and ask before replacing or removing anything. After I approve, create and connect the required nodes using the IDs and pins you found.
>
> **Client:** Reads the graph with `libera_graph_read`, checks available kinds with `libera_graph_list_node_types`, then uses `libera_graph_create_node` and `libera_graph_connect_nodes` for the approved edits. It reads the graph again to confirm the result.

### Start from a sample

> **You:** Add the GpuCurlTurbulence sample to the open document.
>
> **Client:** Calls `libera_create_particle_sample` with that style. The sample is pasted at the root graph (along with its World Field / World Topology / Attribute graphs). For a finished look start here: the menu **File → New from template** offers the same effects. `libera_create_game_effect` adds simple building blocks to work out yourself (hit impact, slash, fire, magic circle, explosion, rain, snow, lightning and others), and `libera_create_effect_sample` adds small samples driven by engine assets (color box, sprite, sprite animation, hit mark).

### Ask what a feature does

> **You:** What does the Attribute Graph card do? Answer from the guide.
>
> **Client:** Calls `libera_docs_search` with `Attribute Graph` (or `language: "ja"` for the Japanese guides), reads the best section with `libera_docs_read`, and summarizes what it is for, where it appears and its limits, naming the page it used.

### Add a reroute to a wire

> **You:** Add a reroute to the existing wire between these two nodes. Preserve other connections.
>
> **Client:** Uses `libera_graph_read` to identify the exact source/target GUIDs and port IDs, then calls `libera_graph_insert_reroute` and reads the graph again.

### Tune a parameter during Live Preview

> **You:** A Live Preview client is connected. Find the node named “Pulse” and raise its existing intensity parameter to `0.75`. Confirm the node and parameter before changing it, then check whether the preview peer reports updated values.
>
> **Client:** Checks `libera_preview_clients`, reads node IDs and parameters with `libera_graph_read`, applies the requested value with `libera_graph_set_parameter`, and can inspect available runtime samples with `libera_preview_telemetry`.

Graph edits update the active authoring document. A connected, compatible engine preview may receive the change; the MCP server does not itself render the effect. Confirm the result in the engine preview and check its diagnostics. For engine setup, see [Connect and deliver](production-workflow.md); for panel locations, see [Windows and panels](editor-reference.md).
