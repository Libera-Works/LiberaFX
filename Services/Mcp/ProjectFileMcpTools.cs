using System.ComponentModel;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

[McpServerToolType]
public sealed class ProjectFileMcpTools
{
    [McpServerTool(Name = "libera_graph_status", ReadOnly = true, OpenWorld = false)]
    [Description("Read the current document path (null for unsaved documents), graph breadcrumbs, editor problems and undo/redo availability. Unavailable to graph-scoped chat requests.")]
    public static Task<string> Status(MainViewModel documents)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        return ChatMcpExecution.InvokeAsync(() =>
        {
            var document = documents.ActiveDocument ?? throw new McpException("No document is open.");
            var graph = document.Workspace;
            var path = graph.CurrentGraphPath;
            return JsonSerializer.Serialize(new
            {
                documentId = document.Id,
                documentPath = Uri.TryCreate(document.FileKey, UriKind.Absolute, out var uri) && uri.IsFile ? uri.LocalPath : null,
                fileName = document.FileName,
                isDirty = document.IsDirty,
                isReadOnly = graph.IsReadOnly,
                breadcrumbs = graph.Breadcrumbs.Select(crumb => new
                {
                    name = crumb.Name, depth = crumb.Depth,
                    nodeId = crumb.Depth > 0 && crumb.Depth <= path.Count ? (Guid?)path[crumb.Depth - 1] : null
                }),
                problems = graph.TypeProblems.Select(problem => new { nodeId = problem.Node.Id, message = problem.Message }),
                canUndo = graph.History.CanUndo, canRedo = graph.History.CanRedo
            });
        });
    }

    [McpServerTool(Name = "libera_graph_open_project", Destructive = false, OpenWorld = false)]
    [Description("Open and activate an absolute local .lfxproj path without a file dialog. Preserves other open documents and their unsaved edits. Reopening an already open file activates it without discarding changes. Validates the project and restores its full history. Unavailable to graph-scoped chat requests.")]
    public static Task<string> Open(MainViewModel documents,
        [Description("Absolute local .lfxproj file path. Relative paths, network shares and URIs are rejected.")] string path) =>
        Execute(() => documents.OpenLocalProjectAsync(path));

    [McpServerTool(Name = "libera_graph_save_project", Destructive = true, OpenWorld = false)]
    [Description("Atomically save the active document and its full history to an absolute local .lfxproj path without a file dialog. Existing files require overwrite=true; another open document's destination is always rejected. Does not create directories. Unavailable to graph-scoped chat requests.")]
    public static Task<string> Save(MainViewModel documents,
        [Description("Absolute local .lfxproj destination path.")] string path,
        [Description("Explicit permission to replace an existing destination file. Defaults to false.")] bool overwrite = false) =>
        Execute(() => documents.SaveLocalProjectAsync(path, overwrite));

    [McpServerTool(Name = "libera_graph_export_spawnable_gpu_ribbon", Destructive = false, OpenWorld = false)]
    [Description("Export the complete unverified Unreal 5.8 DX12 cooked Game effect with GPU Ribbon prototypes, companions and a named template/system index. Each prototype requires its scoped Engine Material mapping and existing Unreal authority. In native-axis World space, unconnected Emitter Position defaults to Actor world translation; a connected value is absolute. Actor rotation and scale are not applied, and Emitter Matrix supplies rows without automatically transforming positions. Live inputs affect future simulation, not existing particles or trails. Finite transforms, static emission and supported inputs are required. PIE material playback is unavailable. Runtime budget may reject instances. Never overwrites; unavailable to graph-scoped chat.")]
    public static async Task<string> ExportSpawnableGpuRibbon(MainViewModel documents,
        [Description("New absolute local .lfxp destination; related prototype, companion and index paths must also be unused.")] string path)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        try
        {
            if (string.IsNullOrWhiteSpace(path) || !Path.IsPathFullyQualified(path) ||
                path.StartsWith(@"\\", StringComparison.Ordinal) ||
                !Path.GetExtension(path).Equals(".lfxp", StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Supply an absolute local .lfxp path.");
            var full = Path.GetFullPath(path);
            if (new Uri(full).IsUnc || OperatingSystem.IsWindows() &&
                full.AsSpan(Path.GetPathRoot(full)!.Length).Contains(':'))
                throw new ArgumentException("Network shares and alternate streams are not supported.");
            return await Dispatcher.UIThread.InvokeAsync(async () =>
            {
                var document = documents.ActiveDocument ?? throw new InvalidOperationException("No document is open.");
                var workspace = document.Workspace;
                if (!ReferenceEquals(documents.ActiveGraphProvider.Graph.Document, workspace))
                    throw new InvalidOperationException("The active document changed.");
                var snapshot = workspace.CreateSnapshot();
                var peers = documents.PreviewTelemetry.Clients()
                    .Where(peer => documents.PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
                if (peers.Length != 1)
                    throw new InvalidOperationException("Connect exactly one resource-identity Unreal peer.");
                var context = await PreviewResourceBindings.ResolveGpuSpawnableRibbonAsync(snapshot,
                    documents.PreviewAssets, peers[0].ClientId, CancellationToken.None);
                if (!ReferenceEquals(documents.ActiveDocument, document) ||
                    !ReferenceEquals(documents.ActiveGraphProvider.Graph.Document, workspace) ||
                    !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                    throw new InvalidOperationException("The document or graph changed; retry.");
                var delivery = ExperimentalGpuSpawnableRibbonPackage.Compile(snapshot, context);
                var paths = ExperimentalGpuSpawnableRibbonPackage.Save(full, delivery);
                return JsonSerializer.Serialize(new
                {
                    path = full, files = paths, engine = "Unreal", verified = false, normalExport = false,
                    approvalGrantedByExport = false,
                    prototypes = delivery.Prototypes.Select(item => new
                    {
                        item.ContainerId, item.SystemId, item.ContainerName, item.SystemName, item.RendererId, item.RendererName,
                        item.CarrierSha256, item.ManifestSha256
                    }),
                    limitations = "Unreal 5.8 DX12 cooked Game only, unverified. Export accepts root and Spawnable GPU Ribbon, ordinary GPU and Fluid programs, at most 16 per scope; multi-system native source is connected but build, runtime and pixels are unverified. CPU Ribbon mixed effects require libera_graph_export_cpu_ribbon_effect instead. World/native axes, finite transforms and static emission; unconnected Emitter Position defaults to Actor world translation, connected input is absolute. Rotation and scale are not automatically applied. PIE material unavailable; runtime budget can reject instances."
                });
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            InvalidOperationException or NotSupportedException or InvalidDataException or JsonException or TimeoutException or
            LibraGpu.Core.GpuValidationException)
        { throw new McpException(RibbonExportError(ex)); }
    }

    [McpServerTool(Name = "libera_graph_export_gpu_ribbon_diagnostic", Destructive = false, OpenWorld = false)]
    [Description("Write an enabled root GPU Chain or per-particle Trail as a Single or Cross Unreal PIE color diagnostic, retaining width profile and wave. The .lfxp and same-stem .lfxribbon.json must stay together; select only the .lfxp in Unreal. Experimental and unverified, no material or normal export. Requires one resource-identity Unreal peer; never overwrites. Unavailable to graph-scoped chat.")]
    public static async Task<string> ExportGpuRibbonDiagnostic(MainViewModel documents,
        [Description("Root GPU Particle GUID with the diagnostic explicitly enabled.")] string nodeId,
        [Description("Absolute local .lfxp destination; no overwrite, URI, network share or alternate stream.")] string path)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        try
        {
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty || string.IsNullOrWhiteSpace(path) ||
                !Path.IsPathFullyQualified(path) || path.StartsWith(@"\\", StringComparison.Ordinal) ||
                !Path.GetExtension(path).Equals(".lfxp", StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Supply a root GPU node ID and an absolute local .lfxp path.");
            var full = Path.GetFullPath(path);
            if (new Uri(full).IsUnc || OperatingSystem.IsWindows() &&
                full.AsSpan(Path.GetPathRoot(full)!.Length).Contains(':'))
                throw new ArgumentException("Network shares and alternate streams are not supported.");
            return await Dispatcher.UIThread.InvokeAsync(async () =>
            {
                var document = documents.ActiveDocument ?? throw new InvalidOperationException("No document is open.");
                var workspace = document.Workspace;
                if (!ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph)
                    throw new InvalidOperationException("Select the root graph.");
                var snapshot = workspace.CreateSnapshot();
                var state = ExperimentalGpuRibbonDiagnostic.ValidateGraphProfile(snapshot, id);
                var peers = documents.PreviewTelemetry.Clients()
                    .Where(peer => documents.PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
                if (peers.Length != 1)
                    throw new InvalidOperationException("Connect exactly one resource-identity Unreal peer.");
                var project = await PreviewResourceBindings.ResolveGpuDiagnosticProjectAsync(
                    documents.PreviewAssets, peers[0].ClientId, CancellationToken.None);
                if (!ReferenceEquals(documents.ActiveDocument, document) ||
                    !ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
                    !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                    throw new InvalidOperationException("The document or graph changed; retry.");
                ExperimentalGpuRibbonDiagnostic.Save(full, snapshot, project, id);
                return JsonSerializer.Serialize(new
                {
                    path = full, companion = Path.ChangeExtension(full, ".lfxribbon.json"),
                    purpose = "Unreal PIE GPU vertex RGBA diagnostic only", verified = false,
                    normalExport = false, materialDisplayed = false,
                    ribbon = state.RibbonMode ?? "Single", topology = state.RibbonTrail is null ? "Chain" : "Trail",
                    trail = state.RibbonTrail, widthProfile = state.RibbonWidthProfile, widthWave = state.RibbonWidthWave,
                    import = "In Unreal use Tools > LIBERA FX diagnostics > Import GPU PIE vertex-color diagnostic; select the .lfxp, not the companion. Keep both files together."
                });
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            InvalidOperationException or NotSupportedException or InvalidDataException or JsonException or TimeoutException or
            LibraGpu.Core.GpuValidationException)
        {
            throw new McpException(RibbonExportError(ex));
        }
    }

    [McpServerTool(Name = "libera_graph_export_gpu_ribbon_material_experiment", Destructive = false, OpenWorld = false)]
    [Description("Write a separate experimental GPU Ribbon material .lfxp and companion. Unreal cooked-only, unverified; requires an independently trusted artifact, Unreal project and material authority and restricted host. Requires exact origin, identity rotation and unit scale; non-origin placement is rejected pending precision-safe support. Origin alone does not guarantee large-world or sub-ULP precision. PIE material playback is unsupported. Export is not approval. Not the PIE diagnostic or normal export. Requires one live resource-identity Unreal peer and a real material binding. Never overwrites; unavailable to graph-scoped chat.")]
    public static async Task<string> ExportGpuRibbonMaterialExperiment(MainViewModel documents,
            [Description("Root GPU Particle GUID with the experimental Chain or Trail Ribbon source enabled.")] string nodeId,
            [Description("Absolute local .lfxp destination; no overwrite, URI, network share or alternate stream.")] string path)
        {
            ChatMcpExecution.RequireProjectFileAccess();
            try
            {
                if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty || string.IsNullOrWhiteSpace(path) ||
                    !Path.IsPathFullyQualified(path) || path.StartsWith(@"\\", StringComparison.Ordinal) ||
                    !Path.GetExtension(path).Equals(".lfxp", StringComparison.OrdinalIgnoreCase))
                    throw new ArgumentException("Supply a root GPU node ID and an absolute local .lfxp path.");
                var full = Path.GetFullPath(path);
                if (new Uri(full).IsUnc || OperatingSystem.IsWindows() &&
                    full.AsSpan(Path.GetPathRoot(full)!.Length).Contains(':'))
                    throw new ArgumentException("Network shares and alternate streams are not supported.");
                return await Dispatcher.UIThread.InvokeAsync(async () =>
                {
                    var document = documents.ActiveDocument ?? throw new InvalidOperationException("No document is open.");
                    var workspace = document.Workspace;
                    if (!ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph)
                        throw new InvalidOperationException("Select the root graph.");
                    var snapshot = workspace.CreateSnapshot();
                    var (_, material) = ExperimentalGpuRibbonDelivery.ValidateGraphProfile(snapshot, id);
                    var state = GpuParticleEditorService.ReadState(snapshot.Nodes.Single(node => node.Id == id));
                    var peers = documents.PreviewTelemetry.Clients()
                        .Where(peer => documents.PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
                    if (peers.Length != 1)
                        throw new InvalidOperationException("Connect exactly one resource-identity Unreal peer.");
                    var resolver = await PreviewResourceBindings.ResolveCpuRibbonDiagnosticAsync(snapshot, material.Id,
                        documents.PreviewAssets, peers[0].ClientId, CancellationToken.None);
                    if (!ReferenceEquals(documents.ActiveDocument, document) ||
                        !ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
                        !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                        throw new InvalidOperationException("The document or graph changed; retry.");
                    ExperimentalGpuRibbonDelivery.SaveCookedCarrier(full, snapshot, resolver, id);
                    return JsonSerializer.Serialize(new
                    {
                        path = full, companion = Path.ChangeExtension(full, ".lfxribbon.json"),
                        purpose = "Unreal cooked-only GPU Ribbon material experiment",
                        engine = "Unreal", verified = false, normalExport = false,
                        ribbon = state.RibbonMode ?? "Single", topology = state.RibbonTrail is null ? "Chain" : "Trail",
                        trail = state.RibbonTrail, widthProfile = state.RibbonWidthProfile, widthWave = state.RibbonWidthWave,
                        placement = "Cooked source path: exact origin, identity rotation and unit scale. Non-origin placement rejected pending precision-safe support; origin does not guarantee large-world or sub-ULP precision. Unverified.",
                        independentTrustedArtifactAndMaterialAuthorityRequired = true,
                        approvalGrantedByExport = false
                    });
                });
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
                InvalidOperationException or NotSupportedException or InvalidDataException or JsonException or TimeoutException or
                LibraGpu.Core.GpuValidationException)
            {
                throw new McpException(RibbonExportError(ex));
            }
        }
    private static string RibbonExportError(Exception error) => error is LibraGpu.Core.GpuValidationException gpu
        ? string.Join("; ", gpu.Diagnostics.Select(item => $"{item.Code}: {item.Message}"))
        : error is IOException or UnauthorizedAccessException
        ? $"{error.Message} Choose a new local filename. If cleanup failed, inspect any matching companion or .ribbon-*.partial files before retrying; do not remove files you do not own."
        : error.Message;

    private static async Task<string> Execute(Func<Task<GraphDocumentViewModel>> action)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        try
        {
            return await Dispatcher.UIThread.InvokeAsync(async () =>
            {
                var document = await action();
                return JsonSerializer.Serialize(new
                {
                    documentId = document.Id,
                    path = new Uri(document.FileKey!).LocalPath,
                    fileName = document.FileName,
                    isDirty = document.IsDirty,
                    nodeCount = document.Workspace.CreateSnapshot().Nodes.Count,
                    historyNodeId = document.Workspace.History.CurrentNodeId
                });
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            InvalidOperationException or NotSupportedException or InvalidDataException or JsonException)
        {
            throw new McpException(ex.Message);
        }
    }
}
