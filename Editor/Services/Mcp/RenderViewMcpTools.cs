using System.ComponentModel;
using System.Text.Json;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #127 step 6 (docs/design/camera-views.md): the Render View each package scope draws into. Edits are one undo step.
[McpServerToolType]
public sealed class RenderViewMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_render_view", ReadOnly = true, OpenWorld = false)]
    [Description("Read which Render View the effect root (scopeId null) and each Spawnable Group draw into; the default is Game, the game camera. Set it with libera_render_view_set. In the help: how a camera in each engine draws another view.")]
    [McpToolHelp("Read the Render View of every package scope of the active effect: the effect root (scopeId null) and each Spawnable Group (scopeId = its node id). A scope's renderers draw into the view it names; the default is Game (the game camera). A scope draws only into cameras that draw its view: an untagged camera draws Game; a camera tagged with view names (Unreal: Libera Render Views component; Unity: LiberaFxRenderViews; Godot: group libera_view_<Name>) or mapped with SetCameraView draws those views. The project chooses the names; only Game has a meaning of its own. The engine logs a view no camera draws.")]
    public static Task<string> Read(ActiveGraphProvider graphs) => Execute(() => Describe(graphs.Graph));

    [McpServerTool(Name = "libera_render_view_set", Destructive = false, OpenWorld = false)]
    [Description("Set the Render View of the effect root (omit scopeId) or of a Spawnable Group (scopeId = its node GUID) as one undoable edit. name: 1 to 32 letters, digits or '_'; Game or empty resets to the default. Returns every scope's Render View.")]
    public static Task<string> Set(ActiveGraphProvider graphs,
        [Description("The view name, for example Game; empty for Game.")] string? name,
        [Description("Spawnable Group node GUID; omit for the effect root.")] string? scopeId = null) =>
        Execute(() =>
        {
            var graph = graphs.Graph;
            Guid? scope = scopeId is null ? null : Guid.TryParse(scopeId, out var parsed) ? parsed : throw new ArgumentException("scopeId must be a GUID.");
            graph.SetScopeRenderView(scope, name);
            return Describe(graph);
        });

    private static object Describe(GraphWorkspaceViewModel graph) => graph.RenderViewScopes()
        .Select(scope => new { scopeId = scope.ScopeId, name = scope.Name, renderView = scope.RenderView }).ToArray();

    private static async Task<string> Execute(Func<object> action) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            try { return JsonSerializer.Serialize(action(), JsonOptions); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
        });
}
