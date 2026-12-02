---
title: Connect an MCP client
---

# Connect an MCP client

LIBERA FX exposes its active authoring graph through a local Model Context Protocol (MCP) server. An MCP client can inspect and edit the graph; this is separate from the engine's Live Preview connection. Keep the editor open with the document you intend to work on active.

Experimental Unreal-only CPU Sprite alpha: `libera_graph_set_cpu_sprite_topology` requires the root system and its sole Sprite renderer IDs plus explicit direction, aggregation, empty policy, includeSelf and budget. Use `libera_graph_get_cpu_sprite_topology` to inspect and `libera_graph_remove_cpu_sprite_topology` to remove it. `libera_graph_export_cpu_sprite_topology` writes a new absolute local `.lfxp` without overwriting; graph-scoped chat cannot use it. It is not normal export, GPU support, or verified rendering; see [CPU particles](cpu-particles.md#experimental-cpu-sprite-alpha-topology-unreal) for strict constraints, material and event limitations.

For the separate **unverified Unreal-only shared CPU Ribbon and Sprite** experiment, `libera_graph_particle_capabilities` reports its availability. Prepare one root CPU Particle with two Sprite Draws and a `CpuRibbonSpriteRoles` node. `libera_graph_describe_node_ports` on the CPU Particle lists the renderer-reference output IDs `cpu-renderer:{renderer GUID}`. Use `libera_graph_connect_nodes` with the CPU Particle `sourceId`, role node `targetId`, the corresponding `sourcePortId`, and `targetPortId` `ribbon` or `sprite`. Use two different outputs; names do not select roles. After preparing the source and bindings described in [CPU particles](cpu-particles.md), call `libera_graph_export_cpu_ribbon_sprite` with the root CPU `nodeId` and a new absolute local `.lfxp` `path`; it resolves renderer IDs from those edges. It cannot overwrite, is unavailable to graph-scoped chat, and writes a same-stem companion. This is not normal export, Unity/Godot support, shipping approval or proof of rendering. PIE requires explicit authored-material opt-in; cooked Game requires separate approvals.

For the separate **unverified Unreal Spawnable Ribbon experiments**, navigate through Spawnable groups to the CPU Particle and use `libera_graph_set_cpu_ribbon_diagnostic`. `libera_graph_export_spawnable_cpu_ribbon` takes that `nodeId` and a new absolute local `.lfxp` `path`, deriving the template ID from the current graph; it never asks for a live spawned instance. Map the Engine Material at `material:0` using the full Spawnable hierarchy. Ribbon-only and shared Sprite support Chain or Trail, Single/Cross, width profiles and waves, nested Spawnables, Delay, root On Destroy, and destroy/signal routes. Trail history is independent per instance, and each wave starts at that instance's spawn time. An optional separate Sprite Engine Material also needs a mapping in the full Spawnable scope. Capacity must be 1–256 and Unreal Max Active Per Template 1–32. Unreal checks the preallocated Sprite stream against a 32 MiB budget at play; an overflow frame stops both renderers. Spawn/Update Particle Input Float, Bool, Vector3 and Vector4 may use Capture/Live and built-in calculations. Other particle systems or drawing, ordinary Graph Groups, group assets, Signal/Mesh inputs, particle outputs, external emission/rate and Game I/O are rejected. Natural end runs On Destroy and lets remaining instances finish; Stop is immediate and does not run On Destroy.

For GPU, `gpu_enable_ribbon_diagnostic` replaces the default Billboard with an experimental Ribbon; it does not add a simultaneous Sprite. `gpu_set_ribbon_renderer_name` changes its optional display name without changing its UUID. `libera_graph_export_spawnable_gpu_ribbon` takes only a new absolute local `.lfxp` `path` and writes the entire effect plus one prototype and companion per GPU Ribbon and a named template/system/renderer index. Import and register each prototype under the existing Unreal cooked authority, then assign its source using the index; instances share that source but have separate runtime ownership. This Unreal 5.8 DX12 cooked Game path uses absolute World positions on native axes. Unconnected **Emitter Position (default)** defaults to the Actor world translation; a connected value is absolute, without addition. Actor rotation and scale are not automatically applied; Emitter Matrix provides rows without transforming positions. Live changes affect future simulation, not existing particles or trails. Finite transforms, static emission and supported inputs are required; PIE material is unavailable and budgets may reject concurrency. The separate root diagnostic retains its origin and identity restriction. Neither command overwrites or works in graph-scoped chat; failed multi-file output may leave new files. Export is not approval or rendering verification. Independent reusable Topology sources and general multiple consumers are not implemented.

For the GPU Spawnable path, a World Origin shift during playback fails closed instead of rebasing existing particles. GPU float precision is limited and large-world-coordinate precision is not guaranteed. Local space and PIE material playback are unsupported.

In CPU or GPU particle Flow, use **Create topology** on the **Topology** card, optionally name it, then add the missing Ribbon or Sprite on that card. The topology belongs to this system, not other systems. A saved draft cannot be exported; delete it to return to the original renderer. MCP uses `libera_graph_create_topology`, `libera_graph_rename_topology_draft` and `libera_graph_delete_topology_draft`. **Replace the default Sprite with experimental Ribbon** remains a separate one-renderer operation.

For CPU, **Add Ribbon sharing the Sprite particles (experimental)** retains the Sprite and adds a distinct Ribbon, material input and role connections in one undo step. An existing Ribbon can instead add a Sprite. Connect the Ribbon to its own Engine Material and set capacity to 1–256. MCP uses `libera_graph_add_shared_cpu_ribbon(nodeId)` and `libera_graph_remove_shared_cpu_ribbon(nodeId)`. Removing the Ribbon retains the topology ID and settings, including profile, wave and Trail, as an unexportable draft. Re-adding restores the settings; reconnect its material input. Undo restores the previous state. Output is experimental and unverified.

The GPU Flow offers the same shared renderer operations, including `gpu_add_shared_ribbon_sprite`, `gpu_remove_shared_ribbon_sprite`, `gpu_set_shared_topology_name` and `gpu_set_shared_sprite_name`. Removing the Sprite retains the topology as an unexportable draft. The separate Unreal cooked export is experimental and unverified, not normal export or playback approval. Sprite uses builtin white, particle color, size and rotation; custom Sprite materials and overrides, PIE and Local space are unsupported. GPU World float precision and actual rendering remain unverified.

Newly identified CPU topologies and shared GPU topologies require project format 26 or group asset format 17. Older topology data remains readable; older editor versions cannot open the new formats.

CPU Flow exposes **Topology name** and the saved topology UUID; names are display-only. `libera_graph_set_cpu_ribbon_topology_name` edits that label, and `libera_graph_inspect_cpu_ribbon_effect` lists the authored scope, system, topology and renderer identities. `libera_graph_export_cpu_ribbon_effect` targets the whole document, not a live runtime instance. Its experimental Unreal implementation is connected in source but build and playback are unverified; CPU Sprite-only systems and other CPU renderer types are rejected.

The inspection result reports `mixedExportAvailable`. Mixed CPU/GPU Ribbon export requires at least one of each Ribbon, and writes a version 3 CPU companion bound to the complete package and GPU prototype index, plus GPU prototype pairs. Prepare CPU material authorities for every distinct Ribbon resource and explicitly approve every CPU entry; each GPU prototype needs separate approval and assignment. This is cooked Unreal 5.8 DX12 only; child Force is source-connected for multi-system effects and single Spawnable CPU Ribbon. GPU actual-material PIE and Local, Fluid and nonempty procedural resources are unsupported. Export is not approval; build, playback and pixels are unverified, and GPU large-world precision is not guaranteed.

Use the CPU Ribbon effect export for a mixed document; the GPU-only export refuses it rather than omitting CPU systems.

The **Export experimental Unreal GPU Ribbon effect…** action is available from a root or Spawnable GPU Ribbon. It writes the complete effect and a prototype and companion for each Ribbon, with at most 16 GPU programs per scope. The writer accepts root and Spawnable Ribbons alongside ordinary GPU and Fluid programs. Native multi-system source is connected, but build, runtime and pixels are unverified. Authored system and topology UUIDs are not runtime instance IDs; no runtime instance selection is required. This GPU-only export rejects CPU Ribbon topology; use the CPU Ribbon effect export for a mixed effect.

## Connect safely

The default Streamable HTTP endpoint is:

```text
http://127.0.0.1:8765/mcp
```

The server binds to loopback only. Run the MCP client on the same computer as LIBERA FX; another machine or a remote/cloud client cannot reach this endpoint through the editor's network listener. Every request must include the `X-LiberaFx-Token` header. Browser-origin requests are blocked.

1. In LIBERA FX, choose **View → MCP connection...**. The **MCP Connection** panel displays the active **Streamable HTTP endpoint** and the `X-LiberaFx-Token`.
2. Select **Show token**, then use the adjacent **Copy** button. Treat the token like a password: do not paste it into a chat, source file, shared configuration, or log. A new editor launch creates a new token.
3. If you need a different port, open **Edit → Settings... → Servers**, change **MCP port**, then select **Save server settings**. Changes take effect after restarting LIBERA FX. Re-open **View → MCP connection...** and use the endpoint shown there.
4. The same panel contains the **AI operator skill** card. **Bundled SKILL.md** shows the included skill location; choose a local destination and select **Install / update** to copy or update it for a compatible agent. The skill is optional connection guidance, not a substitute for MCP authentication.

Japanese UI labels are **表示 → MCP 接続...**, **トークンを表示**, **コピー**, **編集 → 設定... → サーバー**, **MCP ポート**, **サーバー設定を保存**, **同梱 SKILL.md**, **AI 操作用スキル**, and **導入 / 更新**.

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

For Trail/Chain (Ribbon), `libera_graph_particle_capabilities` reports shared CPU/GPU availability, not a connected engine's capability report. `gpu_describe` reports the same `trailChain` status. Legacy version-1 drafts can be created or changed only through MCP; the private UE CPU and GPU Trails below are separate.

Separate unverified UE PIE vertex-color diagnostics are not general Trail/Chain support. `libera_graph_set_cpu_ribbon_diagnostic` enables or removes the fixed root CPU diagnostic; `gpu_enable_ribbon_diagnostic` converts a compatible root GPU particle as one undoable edit. `libera_graph_export_cpu_ribbon_diagnostic` and `libera_graph_export_gpu_ribbon_diagnostic` write a diagnostic-only `.lfxp` and companion to an explicit new local path, never overwriting. Both require one connected Unreal resource-identity peer; CPU additionally requires a real material binding. Neither shows material or textures, enables ordinary export, or proves engine playback. These file-writing tools are unavailable to graph-scoped chat. See [CPU](cpu-particles.md) and [GPU](gpu-particles.md) for profile restrictions.

`libera_graph_inspect_unreal_color_test` checks the current CPU or GPU root graph structure without writing files. Its `graphStructureReady` and `issues` do not check the connected peer, material binding, runtime or pixels. The two export tools perform those applicable peer/binding checks separately. Keep the `.lfxp` and same-name `.lfxribbon.json` together and select only the `.lfxp` in the relevant Unreal diagnostic importer. After a save failure, retry with a new filename; check for conflicting payload, companion or `.ribbon-*.partial` files without deleting files belonging to others.

For private **CPU-only** offscreen investigation, `libera_graph_export_cpu_ribbon_diagnostic` also accepts an explicit `engine` of `Unity` or `Godot` (`Unreal` is the unchanged default). Connect exactly one resource-identity peer for that engine and register the Engine Material's project-specific binding first; it is recorded as provenance, not drawn or approved. Chain/Trail, Single/Cross and authored width curve/wave are retained; unsupported input is rejected without fallback. The output is unverified and is **not** normal export, authored material rendering, GPU playback or a Scene renderer. Unity requires a standalone player with the experimental native and managed options, a trusted isolated project and its packaged diagnostic shader; callers manually advance and copy pixels through the existing component. Godot requires test hooks, `LIBERAFX_CPU_RIBBON_ISOLATED=1` and exactly 4.7.0 stable; callers manually advance and copy pixels, and every subsequent frame waits for the prior blocking readback. The generated companion is not consumed by either entry and is not approval. These paths have not been built or run; API compatibility, pixels, retirement and cost are unverified. The Inspector button remains Unreal-only.

Unity's normal `.lfxp` importer rejects these private packages. An isolated diagnostic harness can supply a byte-identical `.bytes` copy as a `TextAsset`, create a temporary `LiberaFxSpawnableAsset` with `SetPackageBytes`, call `ConfigureForSession`, and use `PlayCpuRibbonColorDiagnostic` with the D-format project ID and camera. Godot's test entry accepts the package bytes and canonical 16-byte project ID directly. Neither entry automatically displays the copied pixels.

`libera_graph_set_cpu_ribbon_mode` and `gpu_set_ribbon_mode` select exact `Single` or `Cross` on an enabled source as one undoable edit; they do not enable normal export and preserve the selected Chain or Trail. CPU and GPU Cross are UE-only and unverified. `libera_graph_set_cpu_ribbon_width_profile` sets a CPU-only width multiplier and normalized distance keys as one edit: pass `keys: null` for an explicit identity curve, or 1–32 ordered objects with `distance`, `value`, `inSlope`, `outSlope`, `inWeight`, `outWeight`, `interpolation` (`Constant`, `Linear`, `Cubic`). Distances are 0–1, values 0–1,000,000, slopes ±1,000,000, weights 0.01–0.99 and scale 0–10,000; all must be finite. Empty curves and GPU nodes are rejected. Each path is normalized independently, with fixed sampling that may miss sharp changes; see [CPU particles](cpu-particles.md).

`libera_graph_set_cpu_ribbon_width_wave` takes null to disable or `{amplitude,distanceCycles,cyclesPerSecond,phaseCycles}` to enable a root CPU wave; an absent width profile becomes an explicit identity curve. `libera_graph_reset_cpu_ribbon_width_profile` removes the profile and wave. Wave seeking is unsupported and UE behavior is unverified.

`libera_graph_export_cpu_ribbon_material_experiment` writes a separate unverified Unreal CPU material experiment for opt-in PIE preview or independently approved cooked playback. An explicit CPU source supports Single, Cross, Trail and width profiles; a draft-free legacy Single is also accepted. Both need a real Unreal binding and one connected identity-capable Unreal peer. Relation is fixed to 1. PIE still needs the imported material mapping and project material authority; cooked playback has additional artifact and host approval requirements. The companion grants no approval. It never overwrites and is unavailable to graph-scoped chat. See [CPU particles](cpu-particles.md) for preview steps and limitations.

`gpu_set_ribbon_width_profile` edits the root GPU profile and optional wave in one undoable edit. `profile` is null or `{widthScale,keys:[{distance,value,inSlope,outSlope,inWeight,outWeight,interpolation}]}`, where interpolation is integer 0 Constant, 1 Linear or 2 Cubic. `wave` is null or `{amplitude,distanceCycles,cyclesPerSecond,phaseCycles}`. A wave without a profile explicitly creates an identity profile; both null remove both. The same key ranges apply as CPU, but GPU rejects nonzero float underflow or subnormal values and float-colliding distances. See [GPU particles](gpu-particles.md) for wave ranges, sampling, scope, limitations and unverified status.

`libera_graph_set_cpu_ribbon_trail` switches an enabled root CPU source between sequential Chain and per-particle Trail, or edits `maxParticles` (1–64), `maxPoints` (2–8) and `minDistance` (0.0001–10000) in one undo step. The private UE path is unverified and can reject configurations that exceed fixed capacity. Normal export and reverse seeking are unsupported; GPU Trail is a separate private setting. See [CPU particles](cpu-particles.md).

`gpu_set_ribbon_trail` selects GPU Trail or sequential Chain and edits `maxParticles`, `maxPoints` and `minDistance` in one undo step. GPU `maxParticles` must equal the current capacity, which must be 1–64; points are 2–8 and distance 0.0001–10000. Unlike CPU, capacity cannot be changed while Trail is enabled. The unverified UE 5.8 DX12 PIE color diagnostic and cooked material path both require an identity actor transform, including position exactly zero; non-origin placement is rejected pending precision-safe support. Origin-only placement does not guarantee precision for authored large coordinates or sub-ULP movement and widths. See [GPU particles](gpu-particles.md) for restrictions and unverified performance.

`libera_graph_export_gpu_ribbon_material_experiment` writes a distinct unverified GPU cooked-only `.lfxp` and companion (legacy Single v9, Cross v11; width profile v13). The existing `gpu_enable_ribbon_diagnostic` tool enables the shared experimental source, not material approval: for material export, connect one Engine Material to the GPU Particle and register its actual Unreal binding; for the v8 Single, v10 Cross or v12 width-profile PIE diagnostic, the root must instead contain only the GPU Particle. Both exports require a connected Unreal peer, never overwrite and remain separate from normal export. Cooked material needs independently trusted artifact, project, material and restricted-host approval in Unreal; a hash is not compiler provenance or approval. The cooked source path rejects non-origin actor placement, rotation and non-unit scale pending precision-safe support. PIE material playback is unsupported. Playback and pixels are unverified. The file-writing tool is unavailable to graph-scoped chat.

There is currently no engine-specific Ribbon export target: Unreal, Unity and Godot all reject compilation of these drafts. Engine-specific implementation work does not by itself enable the feature.

An experimental draft can be edited with `libera_graph_set_particle_topology` on a CPU or GPU Particle container in the current graph. Pass `draft` as `{"version":1,"topology":"Trail","ribbon":"Cross","width":1.0}`, or `null` to remove it. Topology is `Trail` or `Chain`, Ribbon is `Single` or `Cross`, and width is a finite particle-size width multiplier in `[0, 10000]`. Read it with `libera_graph_read_particle_topology`; edits are undoable and saved in the project. This is only an authoring draft: no topology ordering, geometry, width animation, shader or engine behavior is guaranteed yet. A draft on either particle type blocks whole-effect compilation and package export; a GPU particle draft also blocks that particle's GPU source export. Projects containing a draft in the graph or history use format 15, and group assets containing one use format 6, so older versions reject them rather than silently dropping the draft.

`libera_graph_inspect_particle_topology` lists drafts in the current graph and descendants, with particle node IDs, relative container paths, CPU/GPU type and versioned settings. This diagnostic produces no runtime payload. Navigate to the containing graph and pass `null` to `libera_graph_set_particle_topology` to remove a draft before compiling. Alternatively, select the particle and use **Remove Trail / Chain draft** in the Inspector or GPU Flow; removal is undoable and requires an unlocked workspace, node and parameter.

The version 1 draft retains the exact case-sensitive string values shown above, including in inspection results; numeric enum values and unknown fields are rejected. Typed editor validation does not make the draft an executable package contract.

### Add a reroute to a wire

> **You:** Add a reroute to the existing wire between these two nodes. Preserve other connections.
>
> **Client:** Uses `libera_graph_read` to identify the exact source/target GUIDs and port IDs, then calls `libera_graph_insert_reroute` and reads the graph again. This edit participates in the document's Undo history; `libera_graph_undo` can undo one edit.

### Tune a parameter during Live Preview

> **You:** A Live Preview client is connected. Find the node named “Pulse” and raise its existing intensity parameter to `0.75`. Confirm the node and parameter before changing it, then check whether the preview peer reports updated values.
>
> **Client:** Checks `libera_preview_clients`, reads node IDs and parameters with `libera_graph_read`, applies the requested value with `libera_graph_set_parameter`, and can inspect available runtime samples with `libera_preview_telemetry`.

Graph edits update the active authoring document. A connected, compatible engine preview may receive the change; the MCP server does not itself render the effect. Confirm the result in the engine preview and check its diagnostics. For engine setup, see [Connect and deliver](production-workflow.md); for panel locations, see [Windows and panels](editor-reference.md).
