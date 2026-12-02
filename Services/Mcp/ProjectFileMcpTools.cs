using System.ComponentModel;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Gpu;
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

    [McpServerTool(Name = "libera_graph_export_cpu_sprite_topology", Destructive = false, OpenWorld = false)]
    [Description("Write the enabled root CPU Sprite alpha topology to a separate private, unverified Unreal LFXP16 package. Never overwrites. No normal export, GPU, warmup or general topology support. Unavailable to graph-scoped chat.")]
    public static async Task<string> ExportCpuSpriteTopology(MainViewModel documents,
        [Description("The only root CPU Particle GUID.")] string nodeId,
        [Description("Absolute local .lfxp destination; no overwrite, URI, network share or alternate stream.")] string path)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        try
        {
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty || string.IsNullOrWhiteSpace(path) ||
                !Path.IsPathFullyQualified(path) || path.StartsWith(@"\\", StringComparison.Ordinal) ||
                !Path.GetExtension(path).Equals(".lfxp", StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Supply a root CPU node ID and an absolute local .lfxp path.");
            var full = Path.GetFullPath(path);
            if (new Uri(full).IsUnc || OperatingSystem.IsWindows() &&
                full.AsSpan(Path.GetPathRoot(full)!.Length).Contains(':'))
                throw new ArgumentException("Network shares and alternate streams are not supported.");
            return await Dispatcher.UIThread.InvokeAsync(async () =>
            {
                var document = documents.ActiveDocument ?? throw new InvalidOperationException("No document is open.");
                var workspace = document.Workspace;
                if (!ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph)
                    throw new InvalidOperationException("Navigate to the root graph.");
                var snapshot = workspace.CreateSnapshot();
                if (snapshot.Nodes.Count != 1 || snapshot.Nodes[0].Id != id)
                    throw new InvalidOperationException("Select the only root CPU system.");
                var bytes = ExperimentalCpuSpriteTopologyPackage.CompileAuthored(snapshot);
                using var stream = new FileStream(full, FileMode.CreateNew, FileAccess.Write, FileShare.None);
                await stream.WriteAsync(bytes);
                return JsonSerializer.Serialize(new
                {
                    path = full, verified = false, normalExport = false,
                    import = "Import the .lfxp into Unreal as a LibraSpawnableAsset, assign Package and Play. Bind builtin:cpu-particle-alpha/additive to a compatible material.",
                    limitations = "Instance custom data 3 is alpha; material opacity is not guaranteed. Legacy rejects multiple events; opt-in PullBatch is single consumer with Busy while pending. Event and GPU publication are not atomic."
                });
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            InvalidOperationException or NotSupportedException or InvalidDataException or JsonException)
        { throw new McpException(ex.Message); }
    }

    internal static async Task<string> ExportCpuRibbonSprite(MainViewModel documents, string nodeId, string path)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        if (!documents.CpuRibbonSpriteExportAvailable)
            throw new McpException("The experimental CPU Ribbon and Sprite export is not available.");
        try
        {
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty || string.IsNullOrWhiteSpace(path) ||
                !Path.IsPathFullyQualified(path) || path.StartsWith(@"\\", StringComparison.Ordinal) ||
                !Path.GetExtension(path).Equals(".lfxp", StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Supply a root CPU node ID and an absolute local .lfxp path.");
            var full = Path.GetFullPath(path);
            if (new Uri(full).IsUnc || OperatingSystem.IsWindows() &&
                full.AsSpan(Path.GetPathRoot(full)!.Length).Contains(':'))
                throw new ArgumentException("Network shares and alternate streams are not supported.");
            return await Dispatcher.UIThread.InvokeAsync(async () =>
            {
                var document = documents.ActiveDocument ?? throw new InvalidOperationException("No document is open.");
                var workspace = document.Workspace;
                if (!ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph)
                    throw new InvalidOperationException("Navigate to the root graph.");
                var snapshot = workspace.CreateSnapshot();
                if (!CpuParticleSchema.TryResolveSharedRendererRoles(snapshot, id, out var ribbon, out var sprite, out _))
                    throw new InvalidDataException("Connect distinct Sprite Draw outputs from the selected root system to both explicit Ribbon and Sprite roles.");
                var sanitized = CpuParticleSchema.RemoveSharedRendererRoles(snapshot, id, out _, out _);
                var profile = ExperimentalCpuRibbonPackage.ValidateSharedSpriteGraph(sanitized, id, ribbon, sprite);
                var peers = documents.PreviewTelemetry.Clients()
                    .Where(peer => documents.PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
                if (peers.Length != 1)
                    throw new InvalidOperationException("Connect exactly one resource-identity Unreal peer.");
                var resolver = await PreviewResourceBindings.ResolveCpuRibbonDiagnosticAsync(sanitized, profile.MaterialId,
                    documents.PreviewAssets, peers[0].ClientId, CancellationToken.None);
                if (!ReferenceEquals(documents.ActiveDocument, document) ||
                    !ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
                    !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                    throw new InvalidOperationException("The document or graph changed; retry.");
                ExperimentalCpuRibbonPackage.SaveSharedSpriteDelivery(full, sanitized, resolver, id, ribbon, sprite);
                return JsonSerializer.Serialize(new
                {
                    path = full, companion = Path.ChangeExtension(full, ".lfxribbon.json"),
                    verified = false, normalExport = false, engine = "Unreal",
                    purpose = "Experimental cooked Game CPU Ribbon and builtin:white Sprite; no PIE or visual atomicity."
                });
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            InvalidOperationException or NotSupportedException or InvalidDataException or JsonException or TimeoutException)
        { throw new McpException(ex.Message); }
    }

    [McpServerTool(Name = "libera_graph_export_cpu_ribbon_diagnostic", Destructive = false, OpenWorld = false)]
    [Description("Write an enabled root CPU Chain or Trail as a private unverified vertex-color diagnostic. Select Unreal (default, PIE), Unity (manual standalone offscreen) or Godot (manual offscreen, test hooks and 4.7.0 stable only). Requires one matching resource-identity peer and its registered material provenance; the latter is not drawn or approved. No normal export, Scene playback or GPU support. Never overwrites; unavailable to graph-scoped chat.")]
    public static Task<string> ExportCpuRibbonDiagnostic(MainViewModel documents,
        [Description("Root CPU Particle GUID with the diagnostic explicitly enabled.")] string nodeId,
        [Description("Absolute local .lfxp destination; no overwrite, URI, network share or alternate stream.")] string path,
        [Description("Exact target: Unreal (default), Unity or Godot. No automatic fallback.")] string engine = "Unreal") =>
        ExportCpuRibbon(documents, nodeId, path, directMaterial: false, engine: engine);

    [McpServerTool(Name = "libera_graph_export_cpu_ribbon_material_experiment", Destructive = false, OpenWorld = false)]
    [Description("Write a separate experimental CPU Ribbon material .lfxp and companion for unverified Unreal PIE opt-in material preview or separately approved cooked playback. PIE requires existing material authority and project material mapping, but not cooked artifact/host approval; cooked restrictions remain unchanged. Export does not grant approval. Not the PIE vertex-color diagnostic or normal export. Requires one live resource-identity Unreal peer and a real material binding. Never overwrites; unavailable to graph-scoped chat.")]
    public static Task<string> ExportCpuRibbonMaterialExperiment(MainViewModel documents,
        [Description("Root CPU Particle GUID; authored Chain, Trail, Single, Cross and width profiles use their explicit source. A draft-free legacy Single is also accepted.")] string nodeId,
        [Description("Absolute local .lfxp destination; no overwrite, URI, network share or alternate stream.")] string path) =>
        ExportCpuRibbon(documents, nodeId, path, directMaterial: true);

    private static async Task<string> ExportCpuRibbon(MainViewModel documents, string nodeId, string path,
        bool directMaterial, string engine = "Unreal")
    {
        ChatMcpExecution.RequireProjectFileAccess();
        try
        {
            if (engine is not ("Unreal" or "Unity" or "Godot") || directMaterial && engine != "Unreal")
                throw new ArgumentException("Choose the exact CPU diagnostic engine Unreal, Unity or Godot; material export is Unreal-only.");
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty || string.IsNullOrWhiteSpace(path) ||
                !Path.IsPathFullyQualified(path) || path.StartsWith(@"\\", StringComparison.Ordinal) ||
                !Path.GetExtension(path).Equals(".lfxp", StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Supply a root CPU node ID and an absolute local .lfxp path.");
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
                if (!MainViewModel.TryGetCpuDiagnosticSelection(snapshot, id, out var renderer, out var material))
                    throw new InvalidDataException("A root CPU system, one renderer and one Engine Material are required.");
                var settings = ParticleTopology.Read(snapshot.Nodes.Single(node => node.Id == id).Parameters);
                var authored = ExperimentalCpuRibbonPackage.HasAuthoredMaterialSource(settings);
                if (directMaterial && authored)
                    _ = ExperimentalCpuRibbonPackage.ValidateAuthoredMaterialGraph(snapshot, id, renderer);
                else if (directMaterial)
                    _ = ExperimentalCpuRibbonPackage.ValidateGraphProfile(snapshot, id, renderer);
                else
                    _ = ExperimentalCpuRibbonPackage.ValidateDiagnosticGraph(snapshot, id, renderer);
                var peers = documents.PreviewTelemetry.Clients()
                    .Where(peer => documents.PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
                if (peers.Length != 1)
                    throw new InvalidOperationException($"Connect exactly one resource-identity peer for {engine}.");
                var resolver = await PreviewResourceBindings.ResolveCpuRibbonDiagnosticAsync(snapshot, material,
                    documents.PreviewAssets, peers[0].ClientId, CancellationToken.None, engine);
                if (!ReferenceEquals(documents.ActiveDocument, document) ||
                    !ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
                    !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                    throw new InvalidOperationException("The document or graph changed; retry.");
                if (directMaterial && authored)
                    ExperimentalCpuRibbonPackage.SaveAuthoredMaterialDelivery(full, snapshot, resolver, id, renderer);
                else if (directMaterial)
                    ExperimentalCpuRibbonPackage.SaveDirectMaterialDelivery(full, snapshot, resolver, id, renderer, 1, 1);
                else if (engine == "Unreal")
                    ExperimentalCpuRibbonPackage.SaveColorDiagnosticDelivery(full, snapshot, resolver, id, renderer);
                else
                    ExperimentalCpuRibbonPackage.SaveEngineColorDiagnosticDelivery(full, snapshot, resolver, id, renderer);
                return JsonSerializer.Serialize(new
                {
                    path = full, companion = Path.ChangeExtension(full, ".lfxribbon.json"),
                    purpose = directMaterial ? "Unverified Unreal CPU Ribbon material experiment: opt-in PIE preview or separately approved cooked playback" :
                        engine == "Unreal" ? "Unreal PIE vertex-color diagnostic only" : $"{engine} manual offscreen vertex-color diagnostic only",
                    verified = false, normalExport = false, materialDisplayed = directMaterial ? (bool?)null : false,
                    intendedMaterialPlayback = directMaterial,
                    relation = 1, width = settings?.Width ?? 1, engine, projectId = resolver.Project.ProjectId,
                    ribbon = settings?.Ribbon.ToString() ?? "Single", widthCurve = settings?.WidthCurve, widthWave = settings?.WidthWave,
                    topology = settings?.Topology == ParticleTopologyMode.Trail ? "Trail" : "Chain",
                    trail = settings?.TrailSettings,
                    import = directMaterial ? "Import the .lfxp with its companion. PIE requires the imported material mapping, project material authority and explicit PIE authored-material opt-in; cooked playback requires its separate independent approvals." :
                        engine == "Unreal" ? "In Unreal use Window > Import experimental CPU Ribbon PIE color-only diagnostic; select the .lfxp and keep its companion beside it." :
                        engine == "Unity" ? "The normal .lfxp importer rejects this package. In an isolated standalone diagnostic harness, supply a byte-identical .bytes copy as TextAsset, create a temporary spawnable asset with those bytes, ConfigureForSession, and call PlayCpuRibbonColorDiagnostic with the D-format project ID and camera. Companion is not read." :
                        "Use the explicit Godot 4.7.0 stable test-hooks manual offscreen entry with the package bytes and canonical project ID; each frame waits on readback. Companion is not read.",
                    provenanceOnly = engine != "Unreal",
                    limitations = directMaterial ? "PIE is root-only, uses linear 8-bit RGBA and UV0, rejects shear, rebuilds its mesh every frame, and stops on material or mapping changes. Rendering and performance are unverified." :
                        engine == "Unity" ? "Standalone and experimental compile options only; engine-owned vertex color, manual pixels, no material or normal Scene; unverified." :
                        engine == "Godot" ? "Test hooks, isolated mode and Godot 4.7.0 stable only; per-frame blocking readback, engine-owned vertex color and manual pixels; unverified." : null,
                    independentProjectAndMaterialAuthorityRequired = directMaterial,
                    approvalGrantedByExport = false
                });
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            InvalidOperationException or NotSupportedException or InvalidDataException or JsonException or TimeoutException)
        {
            throw new McpException(RibbonExportError(ex));
        }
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
    private static string RibbonExportError(Exception error) => error is IOException or UnauthorizedAccessException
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
