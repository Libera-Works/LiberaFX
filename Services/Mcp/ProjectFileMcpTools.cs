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

    [McpServerTool(Name = "libera_graph_export_cpu_ribbon_sprite", Destructive = false, OpenWorld = false)]
    [Description("Write a separate unverified Unreal-only experimental shared CPU Ribbon and Sprite .lfxp and companion. Connect distinct renderer-reference outputs on the root CPU Particle to the Ribbon and Sprite role inputs first; names do not identify roles. Supports Chain/Trail, Single/Cross, profiles and waves; requires two Sprite Draws, capacity 1–256, builtin:white Sprite texture and one connected Unreal resource-identity peer with explicit material mappings. PIE needs explicit authored-material preview; cooked Game requires separate approvals. No normal export, Unity/Godot or GPU-visual atomicity. Never overwrites; unavailable to graph-scoped chat.")]
    public static async Task<string> ExportCpuRibbonSprite(MainViewModel documents,
        [Description("GUID of the root CPU Particle whose renderer outputs connect to the explicit role node.")] string nodeId,
        [Description("Absolute local .lfxp destination; no overwrite, URI, network share or alternate stream.")] string path)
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
                if (!CpuParticleSchema.TryResolveSharedRendererRoles(snapshot, id, out var ribbon, out var sprite, out var roleError))
                    throw new InvalidDataException(LocalizationService.Shared.Get(roleError));
                var sanitized = CpuParticleSchema.RemoveSharedRendererRoles(snapshot, id, out _, out _);
                var profile = ExperimentalCpuRibbonPackage.ValidateSharedSpriteGraph(sanitized, id, ribbon, sprite);
                var peers = documents.PreviewTelemetry.Clients()
                    .Where(peer => documents.PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
                if (peers.Length != 1)
                    throw new InvalidOperationException("Connect exactly one resource-identity Unreal peer.");
                var resolver = await PreviewResourceBindings.ResolveSharedCpuRibbonAsync(sanitized, profile.MaterialId,
                    profile.SpriteMaterialId, documents.PreviewAssets, peers[0].ClientId, CancellationToken.None);
                if (!ReferenceEquals(documents.ActiveDocument, document) ||
                    !ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
                    !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                    throw new InvalidOperationException("The document or graph changed; retry.");
                ExperimentalCpuRibbonPackage.SaveSharedSpriteDelivery(full, sanitized, resolver, id, ribbon, sprite);
                return JsonSerializer.Serialize(new
                {
                    path = full, companion = Path.ChangeExtension(full, ".lfxribbon.json"),
                    verified = false, normalExport = false, engine = "Unreal",
                    ribbonRendererId = ribbon, spriteRendererId = sprite,
                    spriteMaterial = profile.SpriteMaterialId is null ? "builtin alpha/additive" : "mapped Engine Material",
                    purpose = "Unverified Unreal cooked Game or explicit authored-material PIE preview; builtin:white Sprite texture, no visual atomicity."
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

    [McpServerTool(Name = "libera_graph_export_spawnable_cpu_ribbon", Destructive = false, OpenWorld = false)]
    [Description("Export an unverified Unreal-only CPU Ribbon in a Spawnable-only hierarchy. Ribbon-only and shared Sprite support Chain/Trail, Single/Cross, profiles and waves. Shared Sprite requires explicit role connections and may use builtin white or its own Engine Material mapped to the full Spawnable scope. Capacity 1..256, Max Active Per Template 1..32; Unreal checks preallocated stream capacity against a 32 MiB budget at play and stops both renderers if a frame exceeds the stream. Other particle systems, Graph Groups and Game I/O are rejected. PIE and cooked playback require separate authority. Never overwrites; unavailable to graph-scoped chat.")]
    public static async Task<string> ExportSpawnableCpuRibbon(MainViewModel documents,
        [Description("CPU Particle GUID in the currently open Spawnable template.")] string nodeId,
        [Description("Absolute local .lfxp destination; no overwrite, URI, network share or alternate stream.")] string path)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        try
        {
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty || string.IsNullOrWhiteSpace(path) ||
                !Path.IsPathFullyQualified(path) || path.StartsWith(@"\\", StringComparison.Ordinal) ||
                !Path.GetExtension(path).Equals(".lfxp", StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Supply a CPU node ID and an absolute local .lfxp path.");
            var full = Path.GetFullPath(path);
            if (new Uri(full).IsUnc || OperatingSystem.IsWindows() &&
                full.AsSpan(Path.GetPathRoot(full)!.Length).Contains(':'))
                throw new ArgumentException("Network shares and alternate streams are not supported.");
            return await Dispatcher.UIThread.InvokeAsync(async () =>
            {
                var document = documents.ActiveDocument ?? throw new InvalidOperationException("No document is open.");
                var workspace = documents.ActiveGraphProvider.Graph;
                if (!ReferenceEquals(workspace.Document, document.Workspace) || !workspace.IsSpawnableOnlyGraph)
                    throw new InvalidOperationException("Open a Spawnable reachable through Spawnable groups only.");
                var instancePath = workspace.CurrentGraphPath.ToArray();
                var templateId = instancePath[^1];
                var snapshot = workspace.CreateSnapshot();
                var shared = CpuParticleSchema.ContainsSharedRendererRoles(workspace.CreateCurrentSnapshot());
                var ribbon = Guid.Empty;
                var sprite = Guid.Empty;
                var deliverySnapshot = snapshot;
                Guid materialId;
                Guid? spriteMaterialId = null;
                if (shared)
                {
                    if (!CpuParticleSchema.SpawnableSharedRendererExportAvailable)
                        throw new InvalidOperationException("Spawnable shared Ribbon and Sprite export is not yet available.");
                    deliverySnapshot = CpuParticleSchema.RemoveChildSharedRendererRoles(snapshot, instancePath,
                        id, out ribbon, out sprite);
                    var sharedProfile = ExperimentalCpuRibbonPackage.ValidateChildSharedSpriteGraph(
                        deliverySnapshot, templateId, id, ribbon, sprite);
                    materialId = sharedProfile.MaterialId;
                    spriteMaterialId = sharedProfile.SpriteMaterialId;
                }
                else
                {
                    var profile = ExperimentalCpuRibbonPackage.ValidateChildAuthoredMaterialGraph(snapshot, templateId, id);
                    ribbon = profile.RendererId;
                    materialId = profile.MaterialNodeId;
                }
                var peers = documents.PreviewTelemetry.Clients()
                    .Where(peer => documents.PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
                if (peers.Length != 1)
                    throw new InvalidOperationException("Connect exactly one resource-identity Unreal peer.");
                var resolver = shared
                    ? await PreviewResourceBindings.ResolveSharedCpuRibbonAsync(deliverySnapshot, materialId, spriteMaterialId,
                        documents.PreviewAssets, peers[0].ClientId, CancellationToken.None, instancePath)
                    : await PreviewResourceBindings.ResolveCpuRibbonChildMaterialAsync(snapshot, instancePath,
                        materialId, documents.PreviewAssets, peers[0].ClientId, CancellationToken.None);
                if (!ReferenceEquals(documents.ActiveDocument, document) ||
                    !ReferenceEquals(documents.ActiveGraphProvider.Graph, workspace) || !workspace.IsSpawnableOnlyGraph ||
                    !workspace.CurrentGraphPath.SequenceEqual(instancePath) || !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                    throw new InvalidOperationException("The document, graph or Spawnable scope changed; retry.");
                if (shared)
                    ExperimentalCpuRibbonPackage.SaveChildSharedSpriteDelivery(full, deliverySnapshot, resolver,
                        templateId, id, ribbon, sprite);
                else
                    ExperimentalCpuRibbonPackage.SaveChildAuthoredMaterialDelivery(full, snapshot, resolver, templateId, id);
                return JsonSerializer.Serialize(new
                {
                    path = full, companion = Path.ChangeExtension(full, ".lfxribbon.json"),
                    templateId, systemId = id, rendererId = ribbon, spriteRendererId = shared ? (Guid?)sprite : null,
                    engine = "Unreal", verified = false, normalExport = false, approvalGrantedByExport = false,
                    purpose = shared ? "Unverified Spawnable CPU Ribbon and shared Sprite." :
                        "Unverified Spawnable CPU Chain or Trail material Ribbon; PIE opt-in or separately approved cooked playback.",
                    limitations = shared
                        ? "Chain/Trail, Single/Cross, profiles and waves. Capacity 1..256, Max Active Per Template 1..32; preallocated stream is budget-checked at play and both renderers stop on overflow. Other particle systems, Graph Groups and Game I/O unsupported."
                        : "Other particle systems, Graph Groups and Game I/O unsupported. Simultaneous instances are handled without selection; Trail history and wave age are per instance."
                });
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            InvalidOperationException or NotSupportedException or InvalidDataException or JsonException or TimeoutException)
        { throw new McpException(RibbonExportError(ex)); }
    }

    [McpServerTool(Name = "libera_graph_export_cpu_ribbon_effect", Destructive = false, OpenWorld = false)]
    [Description("Export the complete experimental Unreal 5.8 DX12 cooked Game CPU Ribbon effect, optionally mixed with GPU Ribbon, including root and nested Spawnables without selecting runtime instances. Build, playback and pixels are unverified. Mixed output requires a GPU Ribbon, creates a CPU v3 companion plus GPU index and separately approved prototype pairs; export grants no approval. Child Force is source-connected for multi-system effects and single Spawnable CPU Ribbon. GPU actual-material PIE, Local space, nonempty procedural resources, Fluid, CPU Sprite-only systems and other CPU renderer types are unsupported. Never overwrites; unavailable to graph-scoped chat.")]
    public static async Task<string> ExportCpuRibbonEffect(MainViewModel documents,
        [Description("New absolute local .lfxp destination; the companion and, for mixed effects, GPU index and prototype paths must also be unused.")] string path)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        try
        {
            if (!ExperimentalCpuRibbonAuthoring.EffectExportAvailable)
                throw new InvalidOperationException("Experimental multi-system CPU Ribbon export is pending Unreal integration.");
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
                var selection = ExperimentalCpuRibbonAuthoring.Collect(snapshot);
                var mixed = ExperimentalCpuRibbonAuthoring.ContainsGpu(snapshot);
                if (mixed && !ExperimentalCpuRibbonAuthoring.MixedExportAvailable)
                    throw new InvalidOperationException("Experimental mixed CPU/GPU Ribbon export is pending Unreal integration.");
                if (!mixed)
                    ExperimentalCpuRibbonPackage.ValidateEffectEntries(selection.Projected, selection.Entries);
                var peers = documents.PreviewTelemetry.Clients()
                    .Where(peer => documents.PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
                if (peers.Length != 1)
                    throw new InvalidOperationException("Connect exactly one resource-identity Unreal peer.");
                var context = await PreviewResourceBindings.ResolveUnrealRibbonEffectAsync(snapshot,
                    documents.PreviewAssets, peers[0].ClientId, CancellationToken.None);
                if (!ReferenceEquals(documents.ActiveDocument, document) ||
                    !ReferenceEquals(documents.ActiveGraphProvider.Graph.Document, workspace) ||
                    !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                    throw new InvalidOperationException("The document or graph changed; retry.");
                IReadOnlyList<string>? outputs = null;
                if (mixed)
                {
                    var delivery = ExperimentalCpuRibbonAuthoring.PrepareMixedDelivery(full, snapshot, context.Resolver);
                    outputs = ExperimentalGpuSpawnableRibbonPackage.SaveMixed(delivery.Plan, delivery.Package,
                        delivery.Manifest, delivery.Prototypes);
                }
                else
                    ExperimentalCpuRibbonPackage.SaveEffectDelivery(full, selection.Projected, context.Resolver, selection.Entries);
                return JsonSerializer.Serialize(new
                {
                    path = full, companion = Path.ChangeExtension(full, ".lfxribbon.json"),
                    entries = selection.Entries, runtimeInstanceSelectionRequired = false,
                    mixed, outputs, limitations = mixed
                        ? "Experimental Unreal 5.8 DX12 cooked Game only; build, playback and pixels are unverified. Child Force is source-connected for multi-system effects and single Spawnable CPU Ribbon. GPU actual-material PIE and Local, Fluid and nonempty procedural resources are unsupported. GPU large-world precision is not guaranteed. GPU prototypes require separate approval and assignment."
                        : "Experimental Unreal cooked Game only; build and playback are unverified.",
                    engine = "Unreal", verified = false, normalExport = false, approvalGrantedByExport = false
                });
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            InvalidOperationException or NotSupportedException or InvalidDataException or JsonException or TimeoutException or
            LibraGpu.Core.GpuValidationException)
        { throw new McpException(RibbonExportError(ex)); }
    }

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
