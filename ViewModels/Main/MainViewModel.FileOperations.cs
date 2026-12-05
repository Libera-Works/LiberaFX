using System.Collections.ObjectModel;
using System.Text.Json;
using Avalonia.Platform.Storage;
using CommunityToolkit.Mvvm.Input;
using Dock.Model.Controls;
using Dock.Model.Core;
using Dock.Model.Mvvm.Controls;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;

namespace LiberaFx.ViewModels.Main;

public sealed partial class MainViewModel
{
    private void CreateDocument()
    {
        var workspace = CreateWorkspace(initializeNew: true);
        workspace.ShowStartCards = true;
        var document = new GraphDocumentViewModel(workspace)
        {
            Id = Guid.NewGuid().ToString("N"),
            CanClose = false
        };
        Documents.Add(document);
        _dockFactory.DocumentsDock.AddDocument(document);
        ActivateDocument(document);
        SetFileStatus("Messages.DocumentCreated");
    }

    private async Task OpenProjectsAsync()
    {
        if (_storageProvider is null)
        {
            SetFileStatus("Messages.FilePickerUnavailable");
            return;
        }

        try
        {
            var files = await _storageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
            {
                Title = LocalizationService.Shared.Get("Messages.OpenProjectTitle"),
                AllowMultiple = true,
                FileTypeFilter = [ProjectFileType]
            });

            foreach (var file in files)
            {
                await OpenProjectAsync(file);
            }
        }
        catch (OperationCanceledException)
        {
            return;
        }
        catch (Exception ex) when (IsFileOperationException(ex))
        {
            SetFileStatus("Messages.OpenProjectFailed", ex.Message);
        }
    }

    public async Task OpenProjectPathAsync(string path)
    {
        if (_storageProvider is null) throw new InvalidOperationException("File picker is unavailable.");
        if (!Path.IsPathFullyQualified(path) || !Path.GetExtension(path).Equals(".lfxproj", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Select a local .lfxproj file.");
        var file = await _storageProvider.TryGetFileFromPathAsync(new Uri(Path.GetFullPath(path)))
            ?? throw new FileNotFoundException("Project file was not found.", path);
        await OpenProjectAsync(file);
    }

    private async Task OpenProjectAsync(IStorageFile file)
    {
        var retained = false;
        try
        {
            var fileKey = GetFileKey(file);
            var existing = Documents.FirstOrDefault(document => document.FileKey == fileKey);
            if (existing is not null)
            {
                ActivateDocument(existing);
                SetFileStatus("Messages.AlreadyOpen", file.Name);
                return;
            }

            await using var stream = await file.OpenReadAsync();
            var project = await _projectFiles.LoadAsync(stream);
            AddLoadedProject(project, file.Name, fileKey);
            StoreStorageFile(fileKey, file);
            retained = true;
            SetFileStatus("Messages.ProjectOpened", file.Name);
        }
        catch (Exception ex) when (IsFileOperationException(ex))
        {
            SetFileStatus("Messages.OpenFileFailed", file.Name, ex.Message);
        }
        finally
        {
            if (!retained)
            {
                file.Dispose();
            }
        }
    }

    public async Task ExportVfxAsync()
    {
        var document = ActiveDocument;
        if (document is null)
        {
            SetFileStatus("Messages.NoDocumentToExport");
            return;
        }
        if (_storageProvider is null)
        {
            SetFileStatus("Messages.FilePickerUnavailable");
            return;
        }

        IStorageFile? file = null;
        try
        {
            var snapshot = document.Workspace.CreateSnapshot();
            var topologyDrafts = ParticleTopology.DescribeDrafts(snapshot);
            if (topologyDrafts.Any(draft => draft.Backend == ParticleTopologyBackend.CPU &&
                    draft.Settings.Version != ParticleTopology.CurrentVersion))
            {
                await ExportCpuRibbonEffectAsync();
                return;
            }
            if (topologyDrafts.Any(draft => draft.Backend == ParticleTopologyBackend.GPU &&
                    draft.Settings.Version != ParticleTopology.CurrentVersion))
            {
                await ExportGpuSpawnableRibbonAsync();
                return;
            }
            var cpuRibbonDrafts = ParticleTopology.DescribeDrafts(snapshot);
            if (cpuRibbonDrafts.Count > 0 &&
                cpuRibbonDrafts.All(draft => draft.Backend == ParticleTopologyBackend.CPU &&
                                             draft.Settings.Version != ParticleTopology.CurrentVersion) &&
                CpuRibbonAuthoring.EffectExportAvailable)
            {
                await ExportCpuRibbonEffectAsync();
                return;
            }
            if (TryGetTopologyExportWarning(snapshot, out var warningKey, out var warningArgs))
            {
                SetFileStatus(warningKey, warningArgs);
                return;
            }
            byte[] bytes;
            if (PreviewResourceBindings.HasMappings(snapshot))
            {
                var identityPeers = PreviewTelemetry.Clients()
                    .Where(peer => PreviewAssets.Supports(peer.ClientId, "resourceIdentity"))
                    .ToArray();
                if (identityPeers.Length == 1)
                {
                    var context = await PreviewResourceBindings.ResolveAsync(
                        snapshot, PreviewAssets, identityPeers[0].ClientId, CancellationToken.None);
                    bytes = EffectBinary.Compile(snapshot, context);
                }
                else if (identityPeers.Length > 1)
                {
                    throw new InvalidOperationException("Multiple Resource Identity editors are connected; keep one connected before exporting.");
                }
                else
                {
                    bytes = EffectBinary.Compile(snapshot);
                }
            }
            else
            {
                bytes = EffectBinary.Compile(snapshot);
            }
            file = await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get("Messages.ExportBinaryTitle"),
                DefaultExtension = EffectBinary.FileExtension.TrimStart('.'),
                SuggestedFileName = Path.GetFileNameWithoutExtension(document.FileName) + EffectBinary.FileExtension,
                FileTypeChoices = [VfxBinaryFileType]
            });
            if (file is null) return;
            if (!file.Name.EndsWith(EffectBinary.FileExtension, StringComparison.OrdinalIgnoreCase) ||
                Documents.Any(open => open.FileKey is not null &&
                    string.Equals(open.FileKey, GetFileKey(file), StringComparison.OrdinalIgnoreCase)))
                throw new IOException(LocalizationService.Shared.Get("Messages.Error.ChooseBinaryFile"));

            await WriteStorageFileAtomicallyAsync(file, bytes);
            SetFileStatus("Messages.BinaryExported", file.Name);
        }
        catch (Exception ex) when (IsFileOperationException(ex) ||
                                   ex is InvalidDataException or InvalidOperationException or ArgumentException)
        {
            SetFileStatus("Messages.ExportFailed", ex.Message);
        }
        catch (OperationCanceledException) { }
        finally { file?.Dispose(); }
    }

    private Task ExportCpuRibbonDiagnosticAsync() => ExportCpuRibbonAsync(directMaterial: false);
    private Task ExportCpuRibbonMaterialAsync() => ExportCpuRibbonAsync(directMaterial: true);

    private async Task ExportCpuRibbonEffectAsync()
    {
        if (!CpuRibbonAuthoring.EffectExportAvailable)
        {
            SetFileStatus("SharedRibbon.EffectPending");
            return;
        }
        var document = ActiveDocument;
        if (document is null) { SetFileStatus("Messages.NoDocumentToExport"); return; }
        if (_storageProvider is null) { SetFileStatus("Messages.FilePickerUnavailable"); return; }
        var workspace = document.Workspace;
        if (!ReferenceEquals(ActiveGraphProvider.Graph.Document, workspace))
        {
            SetFileStatus("SpawnableRibbon.Changed");
            return;
        }
        var snapshot = workspace.CreateSnapshot();
        IStorageFile? file = null;
        try
        {
            var selection = CpuRibbonAuthoring.Collect(snapshot);
            var mixed = CpuRibbonAuthoring.ContainsGpu(snapshot);
            if (mixed && !CpuRibbonAuthoring.MixedExportAvailable)
                throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.MixedPending"));
            if (!mixed)
                CpuRibbonPackage.ValidateEffectEntries(selection.Projected, selection.Entries);
            var peers = PreviewTelemetry.Clients()
                .Where(peer => PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
            if (peers.Length != 1)
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.MaterialExperiment.OnePeer"));
            file = await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get("SharedRibbon.EffectPicker"),
                DefaultExtension = "lfxp",
                SuggestedFileName = Path.GetFileNameWithoutExtension(document.FileName) +
                    (mixed ? ".mixed-ribbon-effect.lfxp" : ".cpu-ribbon-effect.lfxp"),
                FileTypeChoices = [new FilePickerFileType(LocalizationService.Shared.Get("Cpu.MaterialExperiment.FileType"))
                    { Patterns = ["*.lfxp"] }]
            });
            if (file is null) return;
            var path = file.TryGetLocalPath()
                ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.Diagnostic.LocalPath"));
            var context = await PreviewResourceBindings.ResolveUnrealRibbonEffectAsync(
                snapshot, PreviewAssets, peers[0].ClientId, CancellationToken.None);
            if (!ReferenceEquals(ActiveDocument, document) ||
                !ReferenceEquals(ActiveGraphProvider.Graph.Document, workspace) ||
                !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                throw new InvalidOperationException(LocalizationService.Shared.Get("SpawnableRibbon.Changed"));
            if (mixed)
            {
                var delivery = CpuRibbonAuthoring.PrepareMixedDelivery(path, snapshot, context.Resolver);
                ExperimentalGpuSpawnableRibbonPackage.SaveMixed(delivery.Plan, delivery.Package, delivery.Manifest,
                    delivery.Prototypes);
                SetFileStatus("SharedRibbon.MixedSaved", file.Name, delivery.Prototypes.Count);
            }
            else
            {
                CpuRibbonPackage.SaveEffectDelivery(path, selection.Projected, context.Resolver, selection.Entries);
                SetFileStatus("SharedRibbon.EffectSaved", file.Name,
                    Path.GetFileName(Path.ChangeExtension(path, ".lfxribbon.json")));
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) when (IsFileOperationException(ex) ||
                                   ex is InvalidDataException or InvalidOperationException or ArgumentException or TimeoutException or
                                       LibraGpu.Core.GpuValidationException)
        {
            SetFileStatus(ex is IOException or UnauthorizedAccessException
                ? "Cpu.Diagnostic.SaveRecovery" : "Cpu.MaterialExperiment.Failed",
                ex is LibraGpu.Core.GpuValidationException gpu
                    ? string.Join("; ", gpu.Diagnostics.Select(item => $"{item.Code}: {item.Message}")) : ex.Message);
        }
        finally { file?.Dispose(); }
    }

    private async Task ExportGpuSpawnableRibbonAsync()
    {
        var document = ActiveDocument;
        if (document is null) { SetFileStatus("Messages.NoDocumentToExport"); return; }
        if (_storageProvider is null) { SetFileStatus("Messages.FilePickerUnavailable"); return; }
        var workspace = document.Workspace;
        if (!ReferenceEquals(ActiveGraphProvider.Graph.Document, workspace))
        {
            SetFileStatus("SpawnableRibbon.Changed");
            return;
        }
        var snapshot = workspace.CreateSnapshot();
        IStorageFile? file = null;
        try
        {
            var peers = PreviewTelemetry.Clients()
                .Where(peer => PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
            if (peers.Length != 1)
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.MaterialExperiment.OnePeer"));
            file = await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get("SpawnableRibbon.GpuPicker"),
                DefaultExtension = "lfxp",
                SuggestedFileName = Path.GetFileNameWithoutExtension(document.FileName) + ".gpu-ribbon-experimental.lfxp",
                FileTypeChoices = [new FilePickerFileType(LocalizationService.Shared.Get("Cpu.MaterialExperiment.FileType"))
                    { Patterns = ["*.lfxp"] }]
            });
            if (file is null) return;
            var path = file.TryGetLocalPath()
                ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.Diagnostic.LocalPath"));
            var context = await PreviewResourceBindings.ResolveGpuSpawnableRibbonAsync(
                snapshot, PreviewAssets, peers[0].ClientId, CancellationToken.None);
            if (!ReferenceEquals(ActiveDocument, document) ||
                !ReferenceEquals(ActiveGraphProvider.Graph.Document, workspace) ||
                !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                throw new InvalidOperationException(LocalizationService.Shared.Get("SpawnableRibbon.Changed"));
            var delivery = ExperimentalGpuSpawnableRibbonPackage.Compile(snapshot, context);
            _ = ExperimentalGpuSpawnableRibbonPackage.Save(path, delivery);
            SetFileStatus("SpawnableRibbon.GpuSaved", file.Name, delivery.Prototypes.Count,
                Path.GetFileNameWithoutExtension(path) + ".gpu-ribbons.json");
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) when (IsFileOperationException(ex) ||
                                   ex is InvalidDataException or InvalidOperationException or ArgumentException or TimeoutException or
                                       LibraGpu.Core.GpuValidationException)
        {
            SetFileStatus("Cpu.MaterialExperiment.Failed", ex.Message);
        }
        finally { file?.Dispose(); }
    }

    private async Task ExportSpawnableCpuRibbonMaterialAsync()
    {
        var document = ActiveDocument;
        if (document is null) { SetFileStatus("Messages.NoDocumentToExport"); return; }
        if (_storageProvider is null) { SetFileStatus("Messages.FilePickerUnavailable"); return; }
        var workspace = ActiveGraphProvider.Graph;
        if (!ReferenceEquals(workspace.Document, document.Workspace) || !workspace.IsSpawnableOnlyGraph ||
            workspace.SelectedNodes.Count != 1 || workspace.SelectedNode is not { } selected ||
            !CpuParticleSchema.IsContainer(selected.Definition.Kind))
        {
            SetFileStatus("SpawnableRibbon.Select");
            return;
        }
        var instancePath = workspace.CurrentGraphPath.ToArray();
        var templateId = instancePath[^1];
        var snapshot = workspace.CreateSnapshot();
        IStorageFile? file = null;
        try
        {
            var shared = CpuParticleSchema.ContainsSharedRendererRoles(workspace.CreateCurrentSnapshot());
            var ribbon = Guid.Empty;
            var sprite = Guid.Empty;
            var deliverySnapshot = snapshot;
            Guid materialId;
            Guid? spriteMaterialId = null;
            if (shared)
            {
                if (!CpuParticleSchema.SpawnableSharedRendererExportAvailable)
                    throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.ChildExportPending"));
                deliverySnapshot = CpuParticleSchema.RemoveChildSharedRendererRoles(snapshot, instancePath,
                    selected.Id, out ribbon, out sprite);
                var sharedProfile = CpuRibbonPackage.ValidateChildSharedSpriteGraph(
                    deliverySnapshot, templateId, selected.Id, ribbon, sprite);
                materialId = sharedProfile.MaterialId;
                spriteMaterialId = sharedProfile.SpriteMaterialId;
            }
            else
                materialId = CpuRibbonPackage.ValidateChildAuthoredMaterialGraph(snapshot, templateId, selected.Id).MaterialNodeId;
            var peers = PreviewTelemetry.Clients()
                .Where(peer => PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
            if (peers.Length != 1)
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.MaterialExperiment.OnePeer"));
            file = await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get("SpawnableRibbon.Picker"),
                DefaultExtension = "lfxp",
                SuggestedFileName = Path.GetFileNameWithoutExtension(document.FileName) + ".spawnable-ribbon-experimental.lfxp",
                FileTypeChoices = [new FilePickerFileType(LocalizationService.Shared.Get("Cpu.MaterialExperiment.FileType"))
                    { Patterns = ["*.lfxp"] }]
            });
            if (file is null) return;
            var path = file.TryGetLocalPath();
            if (path is null || !Path.IsPathFullyQualified(path) ||
                !path.EndsWith(".lfxp", StringComparison.OrdinalIgnoreCase) || new Uri(path).IsUnc ||
                OperatingSystem.IsWindows() && path.AsSpan(Path.GetPathRoot(path)!.Length).Contains(':'))
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.Diagnostic.LocalPath"));
            var resolver = shared
                ? await PreviewResourceBindings.ResolveSharedCpuRibbonAsync(deliverySnapshot, materialId, spriteMaterialId,
                    PreviewAssets, peers[0].ClientId, CancellationToken.None, instancePath)
                : await PreviewResourceBindings.ResolveCpuRibbonChildMaterialAsync(snapshot, instancePath,
                    materialId, PreviewAssets, peers[0].ClientId, CancellationToken.None);
            if (!ReferenceEquals(ActiveDocument, document) ||
                !ReferenceEquals(ActiveGraphProvider.Graph, workspace) || !workspace.IsSpawnableOnlyGraph ||
                !workspace.CurrentGraphPath.SequenceEqual(instancePath) || workspace.SelectedNodes.Count != 1 ||
                workspace.SelectedNode?.Id != selected.Id || !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                throw new InvalidOperationException(LocalizationService.Shared.Get("SpawnableRibbon.Changed"));
            if (shared)
                CpuRibbonPackage.SaveChildSharedSpriteDelivery(path, deliverySnapshot, resolver,
                    templateId, selected.Id, ribbon, sprite);
            else
                CpuRibbonPackage.SaveChildAuthoredMaterialDelivery(path, snapshot, resolver, templateId, selected.Id);
            SetFileStatus("Cpu.MaterialExperiment.SavedPair", file.Name,
                Path.GetFileName(Path.ChangeExtension(path, ".lfxribbon.json")));
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) when (IsFileOperationException(ex) ||
                                   ex is InvalidDataException or InvalidOperationException or ArgumentException or TimeoutException)
        {
            SetFileStatus(ex is IOException or UnauthorizedAccessException
                ? "Cpu.Diagnostic.SaveRecovery" : "Cpu.MaterialExperiment.Failed", ex.Message);
        }
        finally { file?.Dispose(); }
    }

    private async Task ExportCpuRibbonSpriteAsync()
    {
        if (!CpuRibbonSpriteExportAvailable) return;
        var document = ActiveDocument;
        if (document is null) { SetFileStatus("Messages.NoDocumentToExport"); return; }
        if (_storageProvider is null) { SetFileStatus("Messages.FilePickerUnavailable"); return; }
        var workspace = document.Workspace;
        IStorageFile? file = null;
        try
        {
            if (!ReferenceEquals(ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
                workspace.SelectedNodes.Count != 1 || workspace.SelectedNode is not { } selected)
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.MaterialExperiment.SelectSystem"));
            var snapshot = workspace.CreateSnapshot();
            if (!CpuParticleSchema.TryResolveSharedRendererRoles(snapshot, selected.Id,
                    out var ribbon, out var sprite, out var error))
                throw new InvalidOperationException(LocalizationService.Shared.Get(error));
            var sanitized = CpuParticleSchema.RemoveSharedRendererRoles(snapshot, selected.Id, out _, out _);
            var profile = CpuRibbonPackage.ValidateSharedSpriteGraph(sanitized, selected.Id, ribbon, sprite);
            var peers = PreviewTelemetry.Clients()
                .Where(peer => PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
            if (peers.Length != 1)
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.MaterialExperiment.OnePeer"));
            file = await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get("Cpu.SharedRoles.Picker"),
                DefaultExtension = "lfxp",
                SuggestedFileName = Path.GetFileNameWithoutExtension(document.FileName) + ".ribbon-sprite-experimental.lfxp",
                FileTypeChoices = [new FilePickerFileType(LocalizationService.Shared.Get("Cpu.MaterialExperiment.FileType"))
                    { Patterns = ["*.lfxp"] }]
            });
            if (file is null) return;
            var path = file.TryGetLocalPath();
            if (path is null || !Path.IsPathFullyQualified(path) ||
                !path.EndsWith(".lfxp", StringComparison.OrdinalIgnoreCase) || new Uri(path).IsUnc ||
                OperatingSystem.IsWindows() && path.AsSpan(Path.GetPathRoot(path)!.Length).Contains(':'))
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.Diagnostic.LocalPath"));
            var resolver = await PreviewResourceBindings.ResolveSharedCpuRibbonAsync(sanitized, profile.MaterialId,
                profile.SpriteMaterialId, PreviewAssets, peers[0].ClientId, CancellationToken.None);
            if (!ReferenceEquals(ActiveDocument, document) ||
                !ReferenceEquals(ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
                workspace.SelectedNodes.Count != 1 || workspace.SelectedNode?.Id != selected.Id ||
                !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.MaterialExperiment.Changed"));
            CpuRibbonPackage.SaveSharedSpriteDelivery(path, sanitized, resolver, selected.Id, ribbon, sprite);
            SetFileStatus("Cpu.SharedRoles.Saved", file.Name, Path.GetFileName(Path.ChangeExtension(path, ".lfxribbon.json")));
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) when (IsFileOperationException(ex) ||
                                   ex is InvalidDataException or InvalidOperationException or ArgumentException or TimeoutException)
        {
            SetFileStatus("Cpu.SharedRoles.Failed", ex.Message);
        }
        finally { file?.Dispose(); }
    }

    private async Task ExportCpuSpriteTopologyAsync()
    {
        var document = ActiveDocument;
        if (document is null) { SetFileStatus("Messages.NoDocumentToExport"); return; }
        if (_storageProvider is null) { SetFileStatus("Messages.FilePickerUnavailable"); return; }
        var workspace = document.Workspace;
        IStorageFile? file = null;
        try
        {
            if (!ReferenceEquals(ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
                workspace.SelectedNodes.Count != 1 || workspace.SelectedNode is not { } selected)
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.SpriteTopology.SelectRoot"));
            var snapshot = workspace.CreateSnapshot();
            if (snapshot.Nodes.Count != 1 || snapshot.Nodes[0].Id != selected.Id)
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.SpriteTopology.SelectRoot"));
            var bytes = CpuSpriteTopologyPackage.CompileAuthored(snapshot);
            file = await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get("Cpu.SpriteTopology.Picker"),
                DefaultExtension = "lfxp",
                SuggestedFileName = Path.GetFileNameWithoutExtension(document.FileName) + ".sprite-topology-experimental.lfxp",
                FileTypeChoices = [new FilePickerFileType(LocalizationService.Shared.Get("Cpu.SpriteTopology.FileType"))
                    { Patterns = ["*.lfxp"] }]
            });
            if (file is null) return;
            var path = file.TryGetLocalPath();
            if (path is null || !Path.IsPathFullyQualified(path) ||
                !path.EndsWith(".lfxp", StringComparison.OrdinalIgnoreCase) || new Uri(path).IsUnc ||
                OperatingSystem.IsWindows() && path.AsSpan(Path.GetPathRoot(path)!.Length).Contains(':'))
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.Diagnostic.LocalPath"));
            if (!ReferenceEquals(ActiveDocument, document) || !ReferenceEquals(ActiveGraphProvider.Graph, workspace) ||
                !workspace.IsRootGraph || workspace.SelectedNodes.Count != 1 || workspace.SelectedNode?.Id != selected.Id ||
                !GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()))
                throw new InvalidOperationException(LocalizationService.Shared.Get("Cpu.SpriteTopology.Changed"));
            using var stream = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
            await stream.WriteAsync(bytes);
            SetFileStatus("Cpu.SpriteTopology.Saved", file.Name);
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) when (IsFileOperationException(ex) ||
                                   ex is InvalidDataException or InvalidOperationException or ArgumentException)
        { SetFileStatus("Cpu.SpriteTopology.Failed", ex.Message); }
        finally { file?.Dispose(); }
    }

    private async Task ExportCpuRibbonAsync(bool directMaterial)
    {
        var document = ActiveDocument;
        if (document is null) { SetFileStatus("Messages.NoDocumentToExport"); return; }
        if (_storageProvider is null) { SetFileStatus("Messages.FilePickerUnavailable"); return; }
        var workspace = document.Workspace;
        if (directMaterial && !ActiveGraphProvider.Graph.IsRootGraph)
        {
            if (ActiveGraphProvider.Graph.SelectedNode is { } child && GpuParticleEditorService.IsGpu(child.Definition.Kind))
                SetFileStatus("SpawnableRibbon.GpuHelp");
            else
                await ExportSpawnableCpuRibbonMaterialAsync();
            return;
        }
        if (!ReferenceEquals(ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
            workspace.SelectedNodes.Count != 1 || workspace.SelectedNode is not { } selected)
        {
            SetFileStatus(directMaterial ? "Cpu.MaterialExperiment.SelectSystem" : "Cpu.Diagnostic.SelectSystem");
            return;
        }
        var snapshot = workspace.CreateSnapshot();
        var gpu = GpuParticleEditorService.IsGpu(selected.Definition.Kind);
        Guid rendererId = Guid.Empty, materialNodeId = Guid.Empty;
        var cpuAuthored = !gpu && CpuRibbonPackage.HasAuthoredMaterialSource(
            ParticleTopology.Read(selected.Parameters));
        if (directMaterial && !cpuAuthored && ParticleTopology.DescribeDrafts(snapshot).Count != 0)
        {
            SetFileStatus("Cpu.MaterialExperiment.RemoveDraft");
            return;
        }
        if (!gpu && !TryGetCpuDiagnosticSelection(snapshot, selected.Id, out rendererId, out materialNodeId))
        {
            SetFileStatus(directMaterial ? "Cpu.MaterialExperiment.SelectSystem" : "Cpu.Diagnostic.SelectSystem");
            return;
        }
        if (gpu && GpuParticleEditorService.ReadState(selected).Program is not { Version: 2 or 3 })
        {
            SetFileStatus("Gpu.Diagnostic.EnableFirst");
            return;
        }
        if (directMaterial)
        {
            try
            {
                if (gpu)
                    materialNodeId = ExperimentalGpuRibbonDelivery.ValidateGraphProfile(snapshot, selected.Id).Material.Id;
                else if (cpuAuthored)
                    CpuRibbonPackage.ValidateAuthoredMaterialGraph(snapshot, selected.Id, rendererId);
                else
                    CpuRibbonPackage.ValidateGraphProfile(snapshot, selected.Id, rendererId);
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
            {
                SetFileStatus("Cpu.MaterialExperiment.Failed", ex.Message);
                return;
            }
        }
        if (!gpu && !directMaterial && ParticleTopology.Read(snapshot.Nodes.Single(node => node.Id == selected.Id).Parameters)
            is not { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion })
        {
            SetFileStatus("Cpu.Diagnostic.EnableFirst");
            return;
        }
        if (!directMaterial)
        {
            try
            {
                if (gpu) ExperimentalGpuRibbonDiagnostic.ValidateGraphProfile(snapshot, selected.Id);
                else CpuRibbonPackage.ValidateDiagnosticGraph(snapshot, selected.Id, rendererId);
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
            {
                SetFileStatus(gpu ? "Gpu.Diagnostic.Preflight" : "Cpu.Diagnostic.Preflight", ex.Message);
                return;
            }
        }
        var peers = PreviewTelemetry.Clients()
            .Where(peer => PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
        if (peers.Length != 1)
        {
            SetFileStatus(directMaterial ? "Cpu.MaterialExperiment.OnePeer" : "Cpu.Diagnostic.OnePeer");
            return;
        }
        IStorageFile? file = null;
        try
        {
            file = await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get(directMaterial ? "Cpu.MaterialExperiment.PickerTitle" : "Cpu.Diagnostic.PickerTitle"),
                DefaultExtension = "lfxp",
                SuggestedFileName = Path.GetFileNameWithoutExtension(document.FileName) +
                    (directMaterial ? gpu ? ".cooked-material-experimental.lfxp" : ".ribbon-material-experimental.lfxp" : ".pie-color.lfxp"),
                FileTypeChoices = [new FilePickerFileType(LocalizationService.Shared.Get(
                    directMaterial ? "Cpu.MaterialExperiment.FileType" : "Cpu.Diagnostic.FileType"))
                    { Patterns = ["*.lfxp"] }]
            });
            if (file is null) return;
            var path = file.TryGetLocalPath();
            if (path is null || !Path.IsPathFullyQualified(path) ||
                !path.EndsWith(".lfxp", StringComparison.OrdinalIgnoreCase) || new Uri(path).IsUnc ||
                OperatingSystem.IsWindows() && path.AsSpan(Path.GetPathRoot(path)!.Length).Contains(':'))
            {
                SetFileStatus("Cpu.Diagnostic.LocalPath");
                return;
            }
            var resolver = gpu && !directMaterial ? null : await PreviewResourceBindings.ResolveCpuRibbonDiagnosticAsync(
                snapshot, materialNodeId, PreviewAssets, peers[0].ClientId, CancellationToken.None);
            var project = gpu && !directMaterial ? await PreviewResourceBindings.ResolveGpuDiagnosticProjectAsync(
                PreviewAssets, peers[0].ClientId, CancellationToken.None) : null;
            if (!ReferenceEquals(ActiveDocument, document) ||
                !ReferenceEquals(ActiveGraphProvider.Graph, workspace) || !workspace.IsRootGraph ||
                workspace.SelectedNodes.Count != 1 || workspace.SelectedNode?.Id != selected.Id ||
                JsonSerializer.Serialize(workspace.CreateSnapshot()) != JsonSerializer.Serialize(snapshot))
            {
                SetFileStatus(directMaterial ? "Cpu.MaterialExperiment.Changed" : "Cpu.Diagnostic.Changed");
                return;
            }
            if (directMaterial && gpu)
                ExperimentalGpuRibbonDelivery.SaveCookedCarrier(path, snapshot, resolver!, selected.Id);
            else if (directMaterial && cpuAuthored)
                CpuRibbonPackage.SaveAuthoredMaterialDelivery(path, snapshot, resolver!, selected.Id, rendererId);
            else if (directMaterial)
                CpuRibbonPackage.SaveDirectMaterialDelivery(path, snapshot, resolver!, selected.Id, rendererId, 1, 1);
            else if (gpu) ExperimentalGpuRibbonDiagnostic.Save(path, snapshot, project!, selected.Id);
            else CpuRibbonPackage.SaveColorDiagnosticDelivery(path, snapshot, resolver!, selected.Id, rendererId);
            SetFileStatus(directMaterial ? "Cpu.MaterialExperiment.SavedPair" :
                gpu ? "Gpu.Diagnostic.SavedPair" : "Cpu.Diagnostic.SavedPair",
                file.Name, Path.GetFileName(Path.ChangeExtension(path, ".lfxribbon.json")));
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) when (IsFileOperationException(ex) ||
                                   ex is InvalidDataException or InvalidOperationException or ArgumentException or TimeoutException or
                                       LibraGpu.Core.GpuValidationException)
        {
            SetFileStatus(ex is IOException or UnauthorizedAccessException
                ? "Cpu.Diagnostic.SaveRecovery"
                : directMaterial ? "Cpu.MaterialExperiment.Failed" : "Cpu.Diagnostic.Failed", ex.Message);
        }
        finally { file?.Dispose(); }
    }

    internal static bool TryGetCpuDiagnosticSelection(GraphSnapshot snapshot, Guid selectedId,
        out Guid rendererId, out Guid materialNodeId)
    {
        rendererId = materialNodeId = Guid.Empty;
        var system = snapshot.Nodes.SingleOrDefault(node => node.Id == selectedId);
        if (system is null || !CpuParticleSchema.IsContainer(system.Kind) || system.ChildGraph is not { } child)
            return false;
        var renderers = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
        var materials = snapshot.Nodes.Where(node =>
            GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineMaterial").ToArray();
        if (renderers.Length != 1 || materials.Length != 1) return false;
        rendererId = renderers[0].Id;
        materialNodeId = materials[0].Id;
        return true;
    }

    internal static bool TryGetTopologyExportWarning(GraphSnapshot snapshot, out string key, out object?[] args)
    {
        var draft = ParticleTopology.DescribeDrafts(snapshot).FirstOrDefault();
        if (draft is null)
        {
            key = "";
            args = [];
            return false;
        }

        var scope = snapshot;
        var path = new List<GraphNodeSnapshot>();
        foreach (var id in draft.ContainerPath)
        {
            var container = scope.Nodes.First(node => node.Id == id);
            path.Add(container);
            scope = container.ChildGraph!;
        }
        var particle = scope.Nodes.First(node => node.Id == draft.NodeId);
        key = draft.Settings.Version is ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion
            ? path.Count == 0 ? "Cpu.Diagnostic.ExportBlockedRoot" : "Cpu.Diagnostic.ExportBlockedNested"
            : path.Count == 0 ? "Particle.TopologyExportRoot" : "Particle.TopologyExportNested";
        args = path.Count == 0 ? [new TopologyNodeLabel(particle)] :
            [new TopologyNodeLabel(particle), new TopologyPathLabel(path)];
        return true;
    }

    private sealed class TopologyNodeLabel(GraphNodeSnapshot node)
    {
        public override string ToString()
        {
            var definition = GraphNodeDefinition.Find(node.Kind);
            return definition is not null && node.Name == definition.Name
                ? LocalizationService.Shared.GetNodeLabel(definition.DisplayNameKey, node.Name)
                : node.Name;
        }
    }

    private sealed class TopologyPathLabel(IReadOnlyList<GraphNodeSnapshot> nodes)
    {
        public override string ToString() =>
            string.Join(" → ", nodes.Select(node => new TopologyNodeLabel(node).ToString()));
    }

    public async Task<bool> SaveActiveProjectAsync(bool saveAs)
    {
        var document = ActiveDocument;
        if (document is null)
        {
            SetFileStatus("Messages.NoDocumentToSave");
            return false;
        }
        if (!saveAs && document.FileKey is { } key && !_storageFiles.ContainsKey(key) &&
            Uri.TryCreate(key, UriKind.Absolute, out var local) && local.IsFile && !local.IsUnc)
        {
            try
            {
                await SaveLocalProjectAsync(local.LocalPath, overwrite: true);
                return true;
            }
            catch (Exception ex) when (IsFileOperationException(ex) ||
                                       ex is ArgumentException or InvalidOperationException or InvalidDataException)
            {
                SetFileStatus("Messages.SaveProjectFailed", ex.Message);
                return false;
            }
        }
        if (_storageProvider is null)
        {
            SetFileStatus("Messages.FilePickerUnavailable");
            return false;
        }

        IStorageFile? file = null;
        var isCachedFile = false;
        var retainedFile = false;
        try
        {
            if (!saveAs && document.FileKey is not null)
            {
                _storageFiles.TryGetValue(document.FileKey, out file);
                isCachedFile = file is not null;
            }

            file ??= await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get("Messages.SaveProjectTitle"),
                DefaultExtension = ProjectFileService.FileExtension.TrimStart('.'),
                SuggestedFileName = document.FileName,
                FileTypeChoices = [ProjectFileType]
            });

            if (file is null)
            {
                return false;
            }

            await using var buffer = new MemoryStream();
            var savedProject = await _projectFiles.SaveAsync(buffer, document.Workspace);
            await WriteStorageFileAtomicallyAsync(file, buffer.GetBuffer().AsMemory(0, checked((int)buffer.Length)));

            var fileKey = GetFileKey(file);
            var oldFileKey = document.FileKey;
            StoreStorageFile(fileKey, file);
            retainedFile = true;
            document.MarkSaved(
                file.Name,
                fileKey,
                savedProject.Graph,
                savedProject.History);
            if (oldFileKey is not null &&
                oldFileKey != fileKey &&
                !Documents.Any(openDocument => openDocument != document && openDocument.FileKey == oldFileKey))
            {
                ReleaseStorageFile(oldFileKey);
            }

            SetFileStatus("Messages.ProjectSaved", file.Name);
            return true;
        }
        catch (Exception ex) when (IsFileOperationException(ex))
        {
            SetFileStatus("Messages.SaveProjectFailed", ex.Message);
            return false;
        }
        catch (OperationCanceledException)
        {
            return false;
        }
        finally
        {
            if (file is not null && !isCachedFile && !retainedFile)
            {
                file.Dispose();
            }
        }
    }

    public async Task<bool> SaveAllDocumentsAsync()
    {
        var previousDocument = ActiveDocument;
        foreach (var document in Documents.Where(document => document.IsDirty).ToArray())
        {
            ActivateDocument(document);
            if (!await SaveActiveProjectAsync(saveAs: false))
            {
                if (previousDocument is not null && Documents.Contains(previousDocument))
                {
                    ActivateDocument(previousDocument);
                }

                return false;
            }
        }

        if (previousDocument is not null && Documents.Contains(previousDocument))
        {
            ActivateDocument(previousDocument);
        }

        var allSaved = Documents.All(document => !document.IsDirty);
        if (!allSaved)
        {
            SetFileStatus("Messages.DocumentsChangedWhileSaving");
        }

        return allSaved;
    }

    public void CloseActiveDocument(bool discardChanges)
    {
        var document = ActiveDocument
            ?? throw new InvalidOperationException("There is no active document.");
        if (document.IsDirty && !discardChanges)
        {
            throw new InvalidOperationException("Save or discard the document before closing it.");
        }

        var index = Documents.IndexOf(document);
        _dockFactory.RemoveDockable(document, collapse: false);
        Documents.Remove(document);
        if (document.FileKey is not null &&
            !Documents.Any(openDocument => openDocument.FileKey == document.FileKey))
        {
            ReleaseStorageFile(document.FileKey);
        }

        if (Documents.Count == 0)
        {
            CreateDocument();
            return;
        }

        ActivateDocument(Documents[Math.Clamp(index, 0, Documents.Count - 1)]);
    }

}
