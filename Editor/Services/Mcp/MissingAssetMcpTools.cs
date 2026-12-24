using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #117 (docs/design/missing-assets.md): list the document's asset references that cannot be found and reassign them.
[McpServerToolType]
public sealed class MissingAssetMcpTools
{
    [McpServerTool(Name = "libera_missing_assets", ReadOnly = true, OpenWorld = false)]
    [Description("List the asset references of the whole active effect, each present, missing or unverified, with its uses (scope, nodeId, slot). check=true asks the connected engines now. A missing reference is kept as it is and drawn as a fallback. Reassign with libera_missing_assets_reassign. In the help: when a path is unverified, and the names of slots.")]
    [McpToolHelp("List the active effect's asset references (engine assets, textures, meshes, materials) in the whole document, child graphs and Spawnable Groups included, with whether each can be found: present, missing or unverified. A missing reference is kept exactly as authored (opening and saving lose nothing); export still writes it and the engine draws its fallback until it is reassigned. Local files are checked on disk; an engine path is unverified until a connected engine of that kind answered (check=true asks the connected engines now). Each path lists its uses: scope (owner node ids from the root), nodeId, node location, slot (assetPath, material[n], a texture parameter id, mesh or GPU/<resource>). Reassign with libera_missing_assets_reassign.")]
    public static async Task<string> List(ActiveGraphProvider activeGraph, PreviewAssetStore assets,
        [Description("missing (default), unverified, or all.")] string show = "missing",
        [Description("Ask the connected engines about engine paths first (forgets earlier answers).")] bool check = false)
    {
        if (show is not ("missing" or "unverified" or "all")) throw new McpException("show must be missing, unverified or all.");
        if (check)
        {
            var snapshot = await ChatMcpExecution.InvokeAsync(() => activeGraph.Graph.CreateSnapshot());
            var peers = EngineTargets.All.SelectMany(engine => assets.EnginePeers(engine).Select(peer => (peer, engine))).ToArray();
            EngineAssetPresence.Shared.Forget();
            await EngineAssetPresence.Shared.CheckAsync(assets, peers,
                MissingAssets.List(snapshot, _ => null).Select(item => item.Path));
        }
        return await ChatMcpExecution.InvokeAsync(() =>
        {
            var references = MissingAssets.List(activeGraph.Graph.CreateSnapshot()).Where(item => show == "all" ||
                show == "missing" && item.Presence == AssetPresence.Missing ||
                show == "unverified" && item.Presence == AssetPresence.Unverified);
            return JsonSerializer.Serialize(new
            {
                references = references.Select(item => new
                {
                    path = item.Path,
                    status = item.Presence.ToString().ToLowerInvariant(),
                    assetClass = item.AssetClass,
                    uses = item.Uses.Select(use => new
                    {
                        scope = use.Scope, nodeId = use.NodeId, location = use.Location, slot = use.Slot
                    })
                })
            });
        });
    }

    [McpServerTool(Name = "libera_missing_assets_reassign", Destructive = true, OpenWorld = false)]
    [Description("Reassign an asset reference of the active effect: every value that holds path becomes newPath, in the whole document or only on nodeId (scope: its owner node ids from libera_missing_assets; parameterId: one parameter). newPath is an engine asset path or builtin:*. One undoable edit; returns how many values changed. In the help: the assets recorded for each engine.")]
    [McpToolHelp("Reassign an asset reference of the active effect: every value that holds path becomes newPath, in the whole document (child graphs, Spawnable Groups and group instance overrides included), or only on one node with nodeId (scope: its owner node ids from libera_missing_assets, needed when the node appears in several groups; parameterId limits it to one parameter). newPath is an engine asset path (from libera_assets_search) or builtin:*. The engine assets recorded for the reassigned slots follow when they recorded the old path (Unreal, Godot); an engine that records its own reference (Unity) keeps it until the slot is picked from that engine. One undoable edit; returns how many values changed.")]
    public static async Task<string> Reassign(ActiveGraphProvider activeGraph,
        [Description("The asset path to replace, exactly as listed.")] string path,
        [Description("The new engine asset path or builtin:* asset.")] string newPath,
        [Description("Optional: reassign only on this node (GUID).")] string? nodeId = null,
        [Description("Optional: the node's owner node ids from the root, as listed in uses.scope.")] string[]? scope = null,
        [Description("Optional with nodeId: only this parameter.")] string? parameterId = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            Guid? node = null;
            if (nodeId is not null)
                node = Guid.TryParseExact(nodeId, "D", out var id) ? id : throw new McpException("Invalid nodeId.");
            IReadOnlyList<Guid>? owners = null;
            if (scope is not null)
                owners = scope.Select(item => Guid.TryParseExact(item, "D", out var id) ? id : throw new McpException("Invalid scope id.")).ToArray();
            if (node is null && (owners is not null || parameterId is not null))
                throw new McpException("scope and parameterId need nodeId.");
            try
            {
                var replaced = activeGraph.Graph.ReassignAsset(path, newPath, node, owners, parameterId);
                return JsonSerializer.Serialize(new { path, newPath, replaced });
            }
            catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or ArgumentException)
            {
                throw new McpException(ex.Message);
            }
        });
}
