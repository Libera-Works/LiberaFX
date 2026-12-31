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
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.ViewModels.Main;

public sealed partial class MainViewModel
{
    private void CreateDocument()
    {
        var workspace = CreateWorkspace(initializeNew: true);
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

    private void CreateFromTemplate(string? name)
    {
        if (name is null) return;
        var workspace = CreateWorkspace();
        workspace.InitializeFromSnapshot(EffectTemplates.Create(name));
        workspace.EnterLayer(GraphLayer.Effect);
        var document = new GraphDocumentViewModel(workspace) { Id = Guid.NewGuid().ToString("N"), CanClose = false };
        Documents.Add(document);
        _dockFactory.DocumentsDock.AddDocument(document);
        ActivateDocument(document);
        ClosePlaceholder();
        SetFileStatus("Messages.DocumentFromTemplate", LocalizationService.Shared.Get("Template." + name));
    }

    // After the other document has its tab: the dock must not become empty in between.
    private void ClosePlaceholder()
    {
        if (Documents.FirstOrDefault(document => document is { IsPlaceholder: true, FileKey: null, IsDirty: false }) is not { } empty ||
            ReferenceEquals(empty, ActiveDocument)) return;
        _dockFactory.RemoveDockable(empty, collapse: false);
        Documents.Remove(empty);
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
        GraphSnapshot? exported = null;
        try
        {
            // #141: exported packages carry the asset's identity, so the game can take transfers for it.
            document.EnsureAssetId();
            var snapshot = exported = document.Workspace.CreateSnapshot();
            if (TryGetTopologyExportWarning(snapshot, out var warningKey, out var warningArgs))
            {
                SetFileStatus(warningKey, warningArgs);
                return;
            }
            foreach (var note in GlobalGameIoLowering.Notes(snapshot)) Log.Add("Export", note); // #290: names the game cannot use
            // #97: one package per target engine, Name.<engine>.lfxp, from the assets recorded for each engine.
            var baseName = EnginePackageExport.BaseName(document.FileName);
            // Beside the window: the steps of repeated pictures (#542) can take seconds. What is connected is asked here.
            var projects = EngineTargets.Effective(snapshot).ToDictionary(id => id, ConnectedEngineProject);
            Task<IReadOnlyList<EnginePackageExport.EnginePackage>> CompileAs(string name) => Task.Run(() => EnginePackageExport.Compile(snapshot, name, id => projects[id]));
            var (statusKey, statusArgs, status) = (_fileStatusKey, _fileStatusArgs, FileStatus);
            SetFileStatus("Messages.Exporting", baseName);
            var packages = await CompileAs(baseName);
            (FileStatus, _fileStatusKey, _fileStatusArgs) = (status, statusKey, statusArgs);
            if (Services.Native.PackageLoadCheck.TakeNote() is { } notChecked) Log.Add("Export", notChecked);
            foreach (var large in packages.SelectMany(package => package.LargeScopes).Distinct()) Log.Add("Export", DescribeLargeScope(large));
            file = await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get("Messages.ExportBinaryTitle"),
                DefaultExtension = EffectBinary.FileExtension.TrimStart('.'),
                SuggestedFileName = packages[0].FileName,
                FileTypeChoices = [VfxBinaryFileType, VfxBundleFileType]
            });
            if (file is null) return;
            // #244: a .lfxbundle name writes one bundle per engine (the effect and its soft Point Set libraries).
            var bundle = file.Name.EndsWith(EffectBundle.FileExtension, StringComparison.OrdinalIgnoreCase);
            if (!bundle && !file.Name.EndsWith(EffectBinary.FileExtension, StringComparison.OrdinalIgnoreCase))
                throw new IOException(LocalizationService.Shared.Get("Messages.Error.ChooseBinaryFile"));
            var chosenBase = EnginePackageExport.BaseName(bundle ? Path.ChangeExtension(file.Name, EffectBinary.FileExtension) : file.Name);
            if (chosenBase != baseName)
                packages = await CompileAs(chosenBase);
            var localPath = file.TryGetLocalPath();
            var folder = string.IsNullOrWhiteSpace(localPath) ? null : Path.GetDirectoryName(localPath);
            if (folder is null && packages.Count > 1)
                throw new IOException(LocalizationService.Shared.Get("Messages.Error.ExportNeedsFolder"));
            var written = new List<string>();
            foreach (var package in packages)
            {
                if (folder is null)
                {
                    await WriteStorageFileAtomicallyAsync(file, bundle ? package.BundleBytes() : package.Bytes);
                    written.Add(file.Name);
                    continue;
                }
                if (bundle)
                {
                    await WriteLocalFileAtomicallyAsync(Path.Combine(folder, package.BundleFileName), package.BundleBytes());
                    written.Add(package.BundleFileName);
                    continue;
                }
                var target = Path.Combine(folder, package.FileName);
                if (Documents.Any(open => open.FileKey is not null &&
                        string.Equals(open.FileKey, Path.GetFullPath(target), StringComparison.OrdinalIgnoreCase)))
                    throw new IOException(LocalizationService.Shared.Get("Messages.Error.ChooseBinaryFile"));
                await WriteLocalFileAtomicallyAsync(target, package.Bytes);
                written.Add(package.FileName);
                // #215/#244: each soft Point Set library as its own .lfxpts file beside the package; the engine imports it
                // and the user binds it to the effect (a .lfxbundle binds it on import).
                foreach (var libraryFile in package.Libraries)
                {
                    await WriteLocalFileAtomicallyAsync(Path.Combine(folder, libraryFile.FileName), libraryFile.Bytes);
                    written.Add(libraryFile.FileName);
                }
            }
            var projectFile = document.Workspace.ProjectFilePath;
            var notDrawn = await Task.Run(() => RendererReport.Of(snapshot)); // #391
            SetExportedStatus(snapshot, written, projectFile, notDrawn);
        }
        catch (Exception ex) when (IsFileOperationException(ex) ||
                                   ex is InvalidDataException or InvalidOperationException or ArgumentException)
        {
            SetExportFailedStatus(exported, DescribeExportError(ex));
        }
        catch (OperationCanceledException) { } // the user cancelled the export
        finally { file?.Dispose(); }
    }

    // #398: a package that Core refuses is told in the editor's language.
    internal static string DescribeExportError(Exception error) => error switch
    {
        Services.Native.PackageRefusedException refused => LocalizationService.Shared.Get(refused.Unsupported ? "Messages.Error.PackageUnsupported" : "Messages.Error.PackageInvalid", refused.Effect, refused.Engine),
        Services.Native.GpuMemoryException { Scope: var scope, Detail: var detail } => LocalizationService.Shared.Get(scope.Group is null ? "Messages.Error.GpuMemory" : "Messages.Error.GroupGpuMemory",
            scope.Effect, scope.MiB, Services.Native.GpuScopeMemory.LimitMiB, scope.Group) + detail,
        _ => error.Message
    };

    internal static string DescribeLargeScope(Services.Native.GpuScopeMemory scope) => LocalizationService.Shared.Get(scope.Group is null ? "Messages.LargeGpuMemory" : "Messages.LargeGroupGpuMemory",
        scope.Effect, scope.MiB, Services.Native.GpuScopeMemory.LimitMiB, scope.Group);

    // #97: the project a connected engine reports, used when assets are recorded for several of its projects.
    internal EngineProjectIdentity? ConnectedEngineProject(string engine) =>
        AssetBrowser.ConnectedEngines().FirstOrDefault(item => item.Engine == engine)?.ReadyProject;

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
        key = draft.Settings.Kind is ParticleTopologySettingsKind.Diagnostic or ParticleTopologySettingsKind.CrossDiagnostic or ParticleTopologySettingsKind.WidthProfile or ParticleTopologySettingsKind.WidthWave or ParticleTopologySettingsKind.Trail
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

    private bool _choosingSaveFile;

    public Task<bool> SaveActiveProjectAsync(bool saveAs)
    {
        if (ActiveDocument is not { } document)
        {
            SetFileStatus("Messages.NoDocumentToSave");
            return Task.FromResult(false);
        }
        return saveAs || document.FileKey is null ? SaveProjectAsync(document, saveAs) : SaveInTurnAsync(document, () => SaveProjectAsync(document, saveAs));
    }

    private async Task<bool> SaveProjectAsync(GraphDocumentViewModel document, bool saveAs)
    {
        if (!saveAs && document.FileKey is { } key && !_storageFiles.ContainsKey(key) &&
            Uri.TryCreate(key, UriKind.Absolute, out var local) && local.IsFile && !local.IsUnc)
        {
            try
            {
                await SaveLocalProjectAsync(document, local.LocalPath, overwrite: true);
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
        var hasTurn = false;
        try
        {
            if (!saveAs && document.FileKey is not null)
            {
                _storageFiles.TryGetValue(document.FileKey, out file);
                isCachedFile = file is not null;
            }

            if (file is null)
            {
                if (_choosingSaveFile) return false;
                _choosingSaveFile = true;
                try
                {
                    file = await _storageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
                    {
                        Title = LocalizationService.Shared.Get("Messages.SaveProjectTitle"),
                        DefaultExtension = ProjectFileService.FileExtension.TrimStart('.'),
                        SuggestedFileName = document.FileName,
                        FileTypeChoices = [ProjectFileType]
                    });
                }
                finally { _choosingSaveFile = false; }
            }

            if (file is null)
            {
                return false;
            }
            await _projectPathGate.WaitAsync();
            hasTurn = true;
            _waitingSaves.Remove(document);
            if (!Documents.Contains(document)) return false;

            // #141: Save As writes a new asset with its own identity.
            if (saveAs && document.FileKey is not null) document.RenewAssetId();
            document.RenewAssetIdBeside(file.TryGetLocalPath());
            await using var buffer = new MemoryStream();
            var previousPath = document.Workspace.ProjectFilePath;
            await ConvertHistoryForMoveAsync(document, file.TryGetLocalPath());
            var savedProject = await _projectFiles.SaveAsync(buffer, document.Workspace, file.TryGetLocalPath());
            KeepOriginal(document, file.TryGetLocalPath());
            await WriteStorageFileAtomicallyAsync(file, buffer.GetBuffer().AsMemory(0, checked((int)buffer.Length)));

            if (!Documents.Contains(document)) return true; // closed meanwhile; the file has what was to be saved
            var fileKey = GetFileKey(file);
            var oldFileKey = document.FileKey;
            StoreStorageFile(fileKey, file);
            retainedFile = true;
            document.MarkSaved(
                file.Name,
                fileKey,
                savedProject.Graph,
                savedProject.History);
            AfterProjectSaved(document, previousPath, savedProject.HistoryWritten);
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
            if (hasTurn) _projectPathGate.Release();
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
