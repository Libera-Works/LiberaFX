using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// The Draw Stack (docs/design/sort-order.md, #130) for AI clients: read it, move a renderer card, edit Sort Groups.
// Every edit is one undo step of the active document, exactly like a drag in the Draw Order screen.
[McpServerToolType]
public sealed class DrawOrderMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_draw_order", ReadOnly = true, OpenWorld = false)]
    [Description("Read the active effect's Draw Stack: for the effect root (scopeId null) and each Spawnable Group its Sort Groups and sections, each with its renderer cards in draw order (first = drawn first, behind): rendererId, owner, card, sortGroup, sortOrder. In the help: how scopes and Global Order sort against other effects.")]
    [McpToolHelp("Read the active effect's Draw Stack (Draw Order card on the root overview). Scopes: the effect root (scopeId null) and each Spawnable Group (scopeId = its node id), each with its Sort Groups ({name, globalOrder}) and sections: one per Sort Group under the Framebuffer, one per Render Texture slot. Each section lists its renderer cards in draw order (first = drawn first, behind): rendererId, owner (the CPU/GPU Particle or Direct Draw holding it), card, and the stored sortGroup / sortOrder. Order is per scope (the root sorts at the owner, each Spawnable instance at its Instance Matrix position); Global Order (-128..127) maps to the engine's sort priority against other effects.")]
    public static Task<string> Read(ActiveGraphProvider graphs) => Execute(() => Describe(graphs.Graph));

    [McpServerTool(Name = "libera_draw_order_move", Destructive = false, OpenWorld = false)]
    [Description("Move a renderer card in the Draw Stack as one undoable edit: to position index (0 = drawn first) of its section. Under the Framebuffer, groupIndex moves it into another Sort Group of its scope (omit to stay). A renderer never leaves its scope or its Target (set the Target with the hidden renderTarget parameter). Returns the updated Draw Stack.")]
    public static Task<string> Move(ActiveGraphProvider graphs,
        [Description("The renderer node's GUID (rendererId from libera_draw_order).")] string rendererId,
        [Description("Position inside the destination section, 0 = first.")] int index,
        [Description("Sort Group index of the scope (Framebuffer renderers only); omit to keep the current group.")] int? groupIndex = null) =>
        Execute(() =>
        {
            var graph = graphs.Graph;
            var id = Guid.TryParse(rendererId, out var parsed) ? parsed : throw new ArgumentException("rendererId must be a GUID.");
            DrawOrderEdits.Move(graph.Document.CreateSnapshot(), id, groupIndex, index);
            graph.MoveDrawOrderEntry(id, groupIndex, index);
            return Describe(graph);
        });

    [McpServerTool(Name = "libera_draw_order_groups", Destructive = false, OpenWorld = false)]
    [Description("Edit a scope's Sort Groups as one undoable edit. action: add (appends Group1, Group2, ...), rename (index, name: a letter then letters, digits, '_'; renderers naming the group follow), globalOrder (index, globalOrder -128..127: higher draws in front of other effects), remove (index; its renderers move to the end of the first group; one group always stays). scopeId: omit for the effect root, or a Spawnable Group's node GUID. Returns the updated Draw Stack.")]
    public static Task<string> Groups(ActiveGraphProvider graphs,
        [Description("add, rename, globalOrder or remove.")] string action,
        [Description("Spawnable Group node GUID; omit for the effect root.")] string? scopeId = null,
        [Description("The Sort Group's index in the scope (rename, globalOrder, remove).")] int index = 0,
        [Description("New name for rename.")] string? name = null,
        [Description("Global Order for globalOrder.")] int globalOrder = 0) =>
        Execute(() =>
        {
            var graph = graphs.Graph;
            Guid? scope = scopeId is null ? null : Guid.TryParse(scopeId, out var parsed) ? parsed : throw new ArgumentException("scopeId must be a GUID.");
            var root = graph.Document.CreateSnapshot();
            switch (action)
            {
                case "add": DrawOrderEdits.AddGroup(root, scope, out _); graph.AddSortGroup(scope); break;
                case "rename":
                    DrawOrderEdits.RenameGroup(root, scope, CheckIndex(graph, scope, index), name ?? throw new ArgumentException("rename needs a name."));
                    graph.RenameSortGroup(scope, index, name);
                    break;
                case "globalOrder":
                    DrawOrderEdits.SetGlobalOrder(root, scope, CheckIndex(graph, scope, index), globalOrder);
                    graph.SetSortGroupGlobalOrder(scope, index, globalOrder);
                    break;
                case "remove": DrawOrderEdits.RemoveGroup(root, scope, CheckIndex(graph, scope, index)); graph.RemoveSortGroup(scope, index); break;
                default: throw new ArgumentException("action is add, rename, globalOrder or remove.");
            }
            return Describe(graph);
        });

    private static int CheckIndex(GraphWorkspaceViewModel graph, Guid? scope, int index)
    {
        var groups = graph.DrawOrderScopes().FirstOrDefault(item => item.GroupId == scope)?.Groups
            ?? throw new ArgumentException("scopeId is not a Spawnable Group of this effect.");
        return index >= 0 && index < groups.Count ? index : throw new ArgumentException($"index is 0..{groups.Count - 1}.");
    }

    private static object Describe(GraphWorkspaceViewModel graph) => graph.DrawOrderScopes().Select(scope => new
    {
        scopeId = scope.GroupId,
        name = scope.Name,
        sortGroups = scope.Groups,
        sections = scope.Sections().Select(section => new
        {
            target = section.Slot is null ? RenderTargets.Framebuffer : RenderTargets.RenderTexture,
            slot = section.Slot,
            group = section.GroupIndex,
            entries = section.Entries.Select(entry => new
            {
                rendererId = entry.Renderer.Id,
                renderer = entry.Renderer.Name,
                ownerId = entry.Owner?.Id,
                owner = entry.Owner?.Name,
                card = entry.Context,
                sortGroup = entry.StoredGroup,
                sortOrder = entry.SortOrder
            })
        })
    }).ToArray();

    private static async Task<string> Execute(Func<object> action) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            try { return JsonSerializer.Serialize(action(), JsonOptions); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
        });
}
