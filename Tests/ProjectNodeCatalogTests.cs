using System.Reflection;
using System.Text.Json;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

internal static class ProjectNodeCatalogTests
{
    public static void Run()
    {
        var root = Path.Combine(AppDataDirectory.Root, "project-node-tests");
        var firstDirectory = Path.Combine(root, "first");
        var secondDirectory = Path.Combine(root, "second");
        Directory.CreateDirectory(firstDirectory);
        Directory.CreateDirectory(secondDirectory);
        var profilesPath = Path.Combine(root, "profiles.json");
        var legacyId = Guid.NewGuid();
        File.WriteAllText(profilesPath, JsonSerializer.Serialize(new
        {
            Version = 1, ActiveId = legacyId,
            Profiles = new[] { new { Id = legacyId, Name = "Legacy", GroupDirectory = "" } }
        }));
        var profiles = new TeamProfilesService(profilesPath);
        if (profiles.Active.NodeDirectory != "" || profiles.Active.Id != legacyId ||
            profiles.Save(null, "Invalid", "", "relative"))
            throw new InvalidOperationException("Legacy profiles or project node directory validation regressed.");

        var firstType = Guid.NewGuid();
        var secondType = Guid.NewGuid();
        var firstFile = Path.Combine(firstDirectory, "first.json");
        var secondFile = Path.Combine(secondDirectory, "second.json");
        File.WriteAllText(firstFile, Definition(firstType, "First", "Shared"));
        var secondJson = Definition(secondType, "Second", "Shared");
        File.WriteAllText(secondFile, secondJson);
        var advancedType = Guid.NewGuid();
        File.WriteAllText(Path.Combine(secondDirectory, "advanced.json"), AdvancedDefinition(advancedType));
        if (!profiles.Save(null, "First project", "", firstDirectory))
            throw new InvalidOperationException(profiles.Status);
        var firstProfile = profiles.Active.Id;
        if (!profiles.Save(null, "Second project", "", secondDirectory))
            throw new InvalidOperationException(profiles.Status);
        var secondProfile = profiles.Active.Id;
        var reloaded = new TeamProfilesService(profilesPath);
        if (reloaded.Active.NodeDirectory != secondDirectory ||
            reloaded.Profiles.Single(item => item.Id == firstProfile).NodeDirectory != firstDirectory)
            throw new InvalidOperationException("Project node directories did not persist.");

        using var catalog = new NodeDefinitionCatalog(reloaded);
        VerifyAdvanced(catalog, advancedType);
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
        var provider = new ActiveGraphProvider(graph);
        var nodeList = new NodeCatalogViewModel(provider);
        var firstKind = new GraphNodeKind(firstType.ToString("D"));
        var secondKind = new GraphNodeKind(secondType.ToString("D"));
        if (catalog.AvailableDefinitions.Any(item => item.Kind == firstKind) ||
            !catalog.AvailableDefinitions.Any(item => item.Kind == secondKind) ||
            !GraphNodeDefinition.All.Any(item => item.Kind == firstKind) ||
            !GraphNodeDefinition.AuthoringCore.All(catalog.AvailableDefinitions.Contains))
            throw new InvalidOperationException("The catalog did not separate Core, active and retained project definitions.");
        var originalNode = graph.CreateNode(secondKind);
        var original = graph.CreateSnapshot();
        reloaded.Select(firstProfile);
        if (nodeList.ProjectName != "First project" ||
            nodeList.Groups.SelectMany(group => group.Nodes).Any(entry => entry.DragIdentifier == secondKind.Value) ||
            !GraphSnapshot.ContentEquals(original, graph.CreateSnapshot()) ||
            !GraphNodeDefinition.TryFind("Shared", out var selected, graph.AvailableNodeDefinitions) ||
            selected!.Kind != firstKind)
            throw new InvalidOperationException("Project switching changed an open graph or retained another project's search entries.");
        try
        {
            graph.CreateNode(secondKind);
            throw new InvalidOperationException("A stale drag or API request added an inactive project type.");
        }
        catch (ArgumentException) { }

        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 900, Height = 650 };
        window.Show();
        try
        {
            typeof(GraphEditorView).GetMethod("ShowNodeSearch", BindingFlags.Instance | BindingFlags.NonPublic)!
                .Invoke(view, [new Point(120, 120)]);
            var search = view.FindControl<TextBox>("NodeSearchBox")!;
            var results = view.FindControl<ListBox>("NodeSearchResults")!;
            search.Text = "Shared";
            Dispatcher.UIThread.RunJobs();
            if (results.ItemsSource!.Cast<NodeCatalogEntryViewModel>().Single().DragIdentifier != firstKind.Value)
                throw new InvalidOperationException("Quick node search is not scoped to the active project.");
            typeof(GraphEditorView).GetMethod("AddSearchSelection", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(view, null);
            var bothProjects = graph.CreateSnapshot();
            reloaded.Select(secondProfile);
            if (!graph.History.Undo() || graph.Nodes.Count != 1 || graph.Nodes.Single().Definition.Kind != secondKind ||
                !graph.History.Redo() || !GraphSnapshot.ContentEquals(bothProjects, graph.CreateSnapshot()))
                throw new InvalidOperationException("Project switching invalidated cross-project graph history.");
            using (var project = new MemoryStream())
            {
                new ProjectFileService().SaveAsync(project, graph).GetAwaiter().GetResult();
                project.Position = 0;
                var loaded = ProjectDocumentReader.LoadAsync(project).GetAwaiter().GetResult();
                if (!GraphSnapshot.ContentEquals(bothProjects, loaded.Graph))
                    throw new InvalidOperationException("A graph containing retained project types could not round-trip.");
            }
            var listTypes = LiberaFxMcpTools.ListNodeTypes(provider, kinds: [firstType.ToString("D"), secondType.ToString("D")]);
            WaitFor(() => listTypes.IsCompleted);
            using (var types = JsonDocument.Parse(listTypes.GetAwaiter().GetResult()))
            {
                var ids = types.RootElement.EnumerateArray().Select(item => item.GetProperty("typeId").GetGuid()).ToArray();
                if (ids.Contains(firstType) || !ids.Contains(secondType))
                    throw new InvalidOperationException("MCP exposed a hidden project type.");
            }

            var watchedType = Guid.NewGuid();
            var watchedKind = new GraphNodeKind(watchedType.ToString("D"));
            var watchedFile = Path.Combine(secondDirectory, "watched.json");
            // The quick search is a light-dismiss popup: it closes when its window loses activation, which another
            // test process's window causes when suites run in parallel, and a closed search is not refreshed. This
            // check is about refreshing an open search, so keep it open.
            view.FindControl<Avalonia.Controls.Primitives.Popup>("NodeSearchPopup")!.IsLightDismissEnabled = false;
            typeof(GraphEditorView).GetMethod("ShowNodeSearch", BindingFlags.Instance | BindingFlags.NonPublic)!
                .Invoke(view, [new Point(120, 120)]);
            search.Text = "Shared";
            File.WriteAllText(watchedFile, Definition(watchedType, "Watched", "Shared"));
            WaitFor(() => catalog.AvailableDefinitions.Any(item => item.Kind == watchedKind));
            var searchOpen = view.FindControl<Avalonia.Controls.Primitives.Popup>("NodeSearchPopup")!.IsOpen;
            var searchCount = results.ItemsSource!.Cast<NodeCatalogEntryViewModel>().Count();
            var listed = nodeList.Groups.SelectMany(group => group.Nodes).Any(entry => entry.DragIdentifier == watchedKind.Value);
            if (!searchOpen || searchCount != 2 || !listed)
                throw new InvalidOperationException("File watcher updates missed the node list or open quick search " +
                                                    $"(search open {searchOpen}, {searchCount} results, listed {listed}).");
            graph.CreateNode(watchedKind);
            var beforeRemoval = graph.CreateSnapshot();
            File.Delete(watchedFile);
            WaitFor(() => catalog.AvailableDefinitions.All(item => item.Kind != watchedKind));
            if (!GraphSnapshot.ContentEquals(beforeRemoval, graph.CreateSnapshot()) ||
                !graph.History.Undo() || !graph.History.Redo() ||
                !GraphSnapshot.ContentEquals(beforeRemoval, graph.CreateSnapshot()))
                throw new InvalidOperationException("Removing a library definition damaged open graph data or history.");

            File.WriteAllText(secondFile, Definition(secondType, "Second", "Changed"));
            File.WriteAllText(Path.Combine(secondDirectory, "core-collision.json"),
                Definition(GraphNodeDefinition.Core.Single(item => item.Kind == GraphNodeKind.Float).TypeId, "Spoof", "Spoof"));
            File.WriteAllText(Path.Combine(secondDirectory, "name-collision.json"), Definition(Guid.NewGuid(), "First", "Collision"));
            File.WriteAllText(Path.Combine(secondDirectory, "broken.json"), "{invalid");
            catalog.Refresh();
            if (catalog.AvailableDefinitions.Any(item => item.Kind == secondKind) ||
                !catalog.Warnings.Contains("Core") || !catalog.Warnings.Contains("different registered definition") ||
                !catalog.Warnings.Contains("broken.json") || originalNode.Definition.Name != "Shared" ||
                !GraphSnapshot.ContentEquals(beforeRemoval, graph.CreateSnapshot()))
                throw new InvalidOperationException("Invalid or conflicting definitions replaced types used by open graphs.");
            File.WriteAllText(secondFile, secondJson);
            catalog.Refresh();
            if (!catalog.AvailableDefinitions.Any(item => item.Kind == secondKind))
                throw new InvalidOperationException("Restoring a valid definition did not restore its catalog entry.");
            if (!reloaded.Save(secondProfile, "Renamed project", "") ||
                reloaded.Active.NodeDirectory != secondDirectory || nodeList.ProjectName != "Renamed project")
                throw new InvalidOperationException("Editing legacy profile fields lost the node directory or project label.");
        }
        finally
        {
            window.Close();
        }
        VerifySettingsDirectory(firstDirectory, secondDirectory, firstKind, secondKind);
    }

    private static void VerifySettingsDirectory(string firstDirectory, string secondDirectory,
        GraphNodeKind firstKind, GraphNodeKind secondKind)
    {
        var model = new MainViewModel();
        if (!model.TeamProfiles.Save(null, "UI project", "", firstDirectory))
            throw new InvalidOperationException(model.TeamProfiles.Status);
        var settings = new SettingsWindow { DataContext = model };
        try
        {
            settings.Show();
            var settingsTabs = settings.FindControl<TabControl>("SettingsTabs")!;
            settingsTabs.SelectedItem = settingsTabs.Items.OfType<TabItem>().Single(item =>
                item.Header?.ToString() == LiberaFx.Services.Settings.LocalizationService.Shared.Get("Editor.Projects"));
            Dispatcher.UIThread.RunJobs();
            var directory = settings.FindControl<TextBox>("NodeDirectoryBox")!;
            if (directory.Text != firstDirectory)
                throw new InvalidOperationException("The selected project's node directory is not shown in Settings.");
            directory.Text = secondDirectory;
            settings.GetVisualDescendants().OfType<IconButton>().Single(button =>
                AutomationProperties.GetName(button) == LocalizationService.Shared.Get("Editor.SaveProject"))
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (model.TeamProfiles.Active.NodeDirectory != secondDirectory ||
                !model.NodeDefinitions.AvailableDefinitions.Any(item => item.Kind == secondKind) ||
                model.NodeDefinitions.AvailableDefinitions.Any(item => item.Kind == firstKind))
                throw new InvalidOperationException("The Settings save button did not update the project's visible node definitions.");
        }
        finally
        {
            settings.Close();
            model.DisposeStorageFiles();
        }
    }

    private static void WaitFor(Func<bool> ready)
    {
        if (ready()) return;
        var frame = new DispatcherFrame();
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
        using var registration = timeout.Token.Register(() => Dispatcher.UIThread.Post(() => frame.Continue = false));
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(20) };
        timer.Tick += (_, _) =>
        {
            if (ready()) frame.Continue = false;
        };
        timer.Start();
        try { Dispatcher.UIThread.PushFrame(frame); }
        finally { timer.Stop(); }
        if (!ready()) throw new TimeoutException("The project node file watcher did not refresh the catalog.");
    }

    private static string Definition(Guid id, string type, string name) => JsonSerializer.Serialize(new
    {
        schemaVersion = 1, typeId = id, @namespace = "CatalogTest", kind = type, name,
        group = "Project examples", portType = "Float", portCategory = "Parameter",
        inputPorts = Array.Empty<object>(),
        parameters = new[] { new { id = "value", name = "Value", type = "float", defaultValue = 1 } }
    });

    private static string AdvancedDefinition(Guid id) => JsonSerializer.Serialize(new
    {
        schemaVersion = 1, typeId = id, @namespace = "CatalogTest", kind = "AdvancedFixture",
        name = "Advanced fixture", group = "Project examples", portType = "Float", portCategory = "Parameter",
        inputPorts = new object[]
        {
            new { id = "basic", name = "Basic" },
            new { id = "value", name = "Value", displayNameKey = "Panels.Advanced" },
            new { id = "extra", name = "Extra", advanced = true }
        },
        outputPorts = new object[]
        {
            new { id = "result", name = "Result" },
            new { id = "extra", name = "Extra", advanced = true }
        },
        parameters = new object[]
        {
            new { id = "basic", name = "Basic", type = "float", defaultValue = 1 },
            new { id = "value", name = "Value", type = "float", defaultValue = 2, advanced = true },
            new { id = "internalData", name = "Internal", type = "float", defaultValue = 0, hidden = true }
        }
    });

    private static void VerifyAdvanced(NodeDefinitionCatalog catalog, Guid typeId)
    {
        VerifyAdvancedDraftErrors(catalog, typeId);
        VerifyAdvancedRestore(catalog, typeId);
        VerifyConnectedAdvancedParameters(catalog, typeId);
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
        var provider = new ActiveGraphProvider(graph);
        var kind = new GraphNodeKind(typeId.ToString("D"));
        var source = graph.CreateNode(kind);
        var target = graph.CreateNode(kind);
        var existing = graph.CreateNode(GraphNodeKind.Float);
        if (existing.HasAdvanced || existing.Definition.Parameters.Any(p => p.Advanced))
            throw new InvalidOperationException("Existing unannotated definitions must remain basic.");
        graph.SelectNode(target);
        using var pane = new NodePropertiesPaneViewModel(provider);
        if (!target.HasAdvanced || target.IsAdvancedExpanded ||
            target.VisibleInputPorts.Select(p => p.Id).SequenceEqual(["basic"]) == false ||
            target.VisibleOutputPorts.Select(p => p.Id).SequenceEqual(["result"]) == false ||
            pane.VisibleParameters.Select(p => p.Id).SequenceEqual(["basic"]) == false)
            throw new InvalidOperationException("Basic view did not hide advanced fields or preserve hidden data.");

        var before = graph.CreateSnapshot();
        var history = graph.History.CurrentNodeId;
        target.IsAdvancedExpanded = true;
        if (pane.VisibleParameters.All(p => p.Id != "value") ||
            target.VisibleInputPorts.Count != 3 || target.VisibleOutputPorts.Count != 2 ||
            graph.History.CurrentNodeId != history || !GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) ||
            source.IsAdvancedExpanded)
            throw new InvalidOperationException("Advanced display changed graph history, another node, or failed to reveal fields.");
        target.IsAdvancedExpanded = false;

        var typesTask = LiberaFxMcpTools.ListNodeTypes(provider, kinds: [kind.Value], summaryOnly: false);
        WaitFor(() => typesTask.IsCompleted);
        using (var types = JsonDocument.Parse(typesTask.GetAwaiter().GetResult()))
        {
            var definition = types.RootElement[0];
            if (!definition.GetProperty("parameters").EnumerateArray().Single(p => p.GetProperty("id").GetString() == "value")
                    .GetProperty("advanced").GetBoolean() ||
                !definition.GetProperty("inputPorts").EnumerateArray().Single(p => p.GetProperty("id").GetString() == "value")
                    .GetProperty("advanced").GetBoolean() ||
                !definition.GetProperty("parameters").EnumerateArray().Any(p =>
                    p.GetProperty("id").GetString() == "internalData" && p.GetProperty("hidden").GetBoolean()))
                throw new InvalidOperationException("MCP omitted advanced metadata.");
        }
        var gpuTypes = LiberaFxMcpTools.ListNodeTypes(provider, kinds: ["GpuParticle"], summaryOnly: false);
        WaitFor(() => gpuTypes.IsCompleted);
        using (var gpu = JsonDocument.Parse(gpuTypes.GetAwaiter().GetResult()))
        {
            var gpuGraph = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
            var gpuNode = gpuGraph.CreateNode(new GraphNodeKind("GpuParticle"));
            var gpuPorts = LiberaFxMcpTools.DescribeNodePorts(new ActiveGraphProvider(gpuGraph), gpuNode.Id.ToString("D"));
            WaitFor(() => gpuPorts.IsCompleted);
            using var instance = JsonDocument.Parse(gpuPorts.GetAwaiter().GetResult());
            var catalogInputs = gpu.RootElement[0].GetProperty("inputPorts");
            var instanceInputs = instance.RootElement.GetProperty("inputPorts");
            // #181: an instance adds its renderers' own pins (the default Sprite renderer's Material) after the catalog's.
            var instanceIds = instanceInputs.EnumerateArray().Select(p => p.GetProperty("id").GetString()!).ToArray();
            if (catalogInputs.GetArrayLength() == 0 ||
                !catalogInputs.EnumerateArray().Select(p => p.GetProperty("id").GetString())
                    .SequenceEqual(instanceIds.Take(catalogInputs.GetArrayLength())) ||
                instanceIds.Skip(catalogInputs.GetArrayLength()).Count(id => id.StartsWith("cpu:", StringComparison.Ordinal)) != 1 ||
                instanceIds.Length != catalogInputs.GetArrayLength() + 1 ||
                gpu.RootElement[0].GetProperty("outputPorts").GetArrayLength() != 0 ||
                instance.RootElement.GetProperty("outputPorts").GetArrayLength() != 0)
                throw new InvalidOperationException("GPU catalog and instance must agree on actual container input/output pins.");
        }
        var edit = LiberaFxMcpTools.SetParameter(provider, target.Id.ToString("D"), "value", JsonSerializer.SerializeToElement(4));
        WaitFor(() => edit.IsCompleted);
        _ = edit.GetAwaiter().GetResult();
        target.IsAdvancedExpanded = true;
        var editor = pane.VisibleParameters.Single(p => p.Id == "value");
        editor.ValueText = "not a number";
        target.IsAdvancedExpanded = false;
        if (string.IsNullOrEmpty(editor.Status) || !target.AdvancedSummary.Contains("1"))
            throw new InvalidOperationException("Collapsed advanced field errors must remain discoverable.");
        editor.ValueText = "4";
        var connect = LiberaFxMcpTools.ConnectNodes(provider, source.Id.ToString("D"), target.Id.ToString("D"), "value", "extra");
        WaitFor(() => connect.IsCompleted);
        _ = connect.GetAwaiter().GetResult();
        if (!target.VisibleInputPorts.Any(p => p.Id == "value") || !source.VisibleOutputPorts.Any(p => p.Id == "extra") ||
            target.VisibleInputPorts.Any(p => p.Id == "extra"))
            throw new InvalidOperationException("Connected advanced endpoints must remain visible while collapsed.");
        var ports = LiberaFxMcpTools.DescribeNodePorts(provider, target.Id.ToString("D"));
        WaitFor(() => ports.IsCompleted);
        using (var result = JsonDocument.Parse(ports.GetAwaiter().GetResult()))
        {
            if (!result.RootElement.GetProperty("inputPorts").EnumerateArray()
                    .Any(p => p.GetProperty("id").GetString() == "extra" && p.GetProperty("advanced").GetBoolean()) ||
                !result.RootElement.GetProperty("parameters").EnumerateArray()
                    .Any(p => p.GetProperty("id").GetString() == "value" && p.GetProperty("advanced").GetBoolean()) ||
                result.RootElement.GetProperty("parameters").EnumerateArray()
                    .Any(p => p.GetProperty("id").GetString() == "internalData"))
                throw new InvalidOperationException("MCP omitted a collapsed unconnected pin.");
        }

        var otherGraph = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
        var other = otherGraph.CreateNode(kind);
        var view = new GraphEditorView { DataContext = graph };
        var otherView = new GraphEditorView { DataContext = otherGraph };
        var inspector = new NodePropertiesView { DataContext = pane };
        var window = new Window
        {
            Width = 1400, Height = 800,
            Content = new Grid
            {
                ColumnDefinitions = new ColumnDefinitions("*,*,300"),
                Children = { view, otherView, inspector }
            }
        };
        Grid.SetColumn(otherView, 1);
        Grid.SetColumn(inspector, 2);
        var localization = LocalizationService.Shared;
        var oldUi = localization.SelectedLanguage;
        var oldNodes = localization.SelectedNodeLanguage;
        window.Show();
        try
        {
            target.IsAdvancedExpanded = true;
            if (other.IsAdvancedExpanded) throw new InvalidOperationException("Workspaces share advanced display state.");
            target.IsAdvancedExpanded = false;
            foreach (var language in new[] { "en", "ja" })
            {
                localization.SelectedLanguage = localization.Languages.Single(item => item.Id == language);
                localization.SelectedNodeLanguage = localization.Languages.Single(item => item.Id == language);
                Dispatcher.UIThread.RunJobs();
                window.UpdateLayout();
                Dispatcher.UIThread.RunJobs();
                var input = target.VisibleInputPorts.Single(p => p.Id == "value");
                if (input.Name != localization.GetNodeLabel("Panels.Advanced", "Value") ||
                    !graph.Connections.Single().Description.Contains(input.Name, StringComparison.Ordinal))
                    throw new InvalidOperationException("Connected advanced pin localization did not refresh.");
                var targetView = view.GetVisualDescendants().OfType<GraphNodeView>()
                    .Single(item => ReferenceEquals(item.DataContext, target));
                var inline = target.VisibleInlineParameters.Single(p => p.Id == "value");
                if (!targetView.GetVisualDescendants().OfType<Control>().Any(item =>
                        item.IsEffectivelyVisible && item.Tag is GraphInputPortDefinition pin && pin.Id == "value") ||
                    !targetView.GetVisualDescendants().OfType<TextBlock>().Any(item =>
                        item.IsEffectivelyVisible && item.Text == inline.InlineDisplayValue) ||
                    !pane.VisibleParameters.Any(p => p.Id == "value" && p.HasConnection))
                    throw new InvalidOperationException("Connected advanced pin and value must be rendered in each language.");
            }
        }
        finally
        {
            localization.SelectedNodeLanguage = oldNodes;
            localization.SelectedLanguage = oldUi;
            window.Close();
        }

        var saved = graph.CreateSnapshot();
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
            if (!GraphSnapshot.ContentEquals(saved, loaded.Graph))
                throw new InvalidOperationException("Advanced edits did not round-trip.");
        }
        if (!graph.History.Undo() || graph.Connections.Count != 0 ||
            !graph.History.Redo() || graph.Connections.Count != 1)
            throw new InvalidOperationException("Advanced connection undo/redo failed.");
        var restoredTarget = graph.GetNode(target.Id);
        var restoredSource = graph.GetNode(source.Id);
        if (!restoredTarget.VisibleInputPorts.Any(p => p.Id == "value") ||
            !restoredSource.VisibleOutputPorts.Any(p => p.Id == "extra"))
            throw new InvalidOperationException("Restored advanced connections lost their visible endpoints.");
    }

    private static void VerifyAdvancedDraftErrors(NodeDefinitionCatalog catalog, Guid typeId)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
        var target = graph.CreateNode(new GraphNodeKind(typeId.ToString("D")));
        var other = graph.CreateNode(GraphNodeKind.Float);
        graph.SelectNode(target);
        var provider = new ActiveGraphProvider(graph);
        using var first = new NodePropertiesPaneViewModel(provider);
        using var second = new NodePropertiesPaneViewModel(provider);
        second.TogglePin();
        target.IsAdvancedExpanded = true;
        var firstEditor = first.VisibleParameters.Single(p => p.Id == "value");
        var secondEditor = second.VisibleParameters.Single(p => p.Id == "value");
        firstEditor.ValueText = "invalid";
        secondEditor.ValueText = "invalid";
        graph.SelectNode(other);
        graph.SelectNode(target);
        firstEditor.ValueText = "invalid again";
        if (!string.IsNullOrEmpty(firstEditor.Status) || string.IsNullOrEmpty(secondEditor.Status) ||
            target.AdvancedSummary != LocalizationService.Shared.Get("Panels.AdvancedSummary", 0, 0, 1))
            throw new InvalidOperationException("Discarding one inspector draft must not retain its error or erase another draft.");

        var same = LiberaFxMcpTools.SetParameter(provider, target.Id.ToString("D"), "value", JsonSerializer.SerializeToElement(2));
        WaitFor(() => same.IsCompleted);
        _ = same.GetAwaiter().GetResult();
        if (!string.IsNullOrEmpty(secondEditor.Status) ||
            target.AdvancedSummary != LocalizationService.Shared.Get("Panels.AdvancedSummary", 0, 0, 0))
            throw new InvalidOperationException("A valid no-op MCP correction must clear stale errors in all inspectors.");

        var current = first.VisibleParameters.Single(p => p.Id == "value");
        current.ValueText = "invalid";
        graph.SetParameter(target, "basic", JsonSerializer.SerializeToElement(3));
        if (string.IsNullOrEmpty(current.Status))
            throw new InvalidOperationException("An unrelated parameter edit must not erase a draft error.");
        var edit = LiberaFxMcpTools.SetParameter(provider, target.Id.ToString("D"), "value", JsonSerializer.SerializeToElement(4));
        WaitFor(() => edit.IsCompleted);
        _ = edit.GetAwaiter().GetResult();
        if (!string.IsNullOrEmpty(current.Status) ||
            target.AdvancedSummary != LocalizationService.Shared.Get("Panels.AdvancedSummary", 1, 0, 0))
            throw new InvalidOperationException("An external correction must clear the old draft error.");
        current.ValueText = "invalid";
        if (!graph.History.Undo()) throw new InvalidOperationException("Undo fixture failed.");
        var restored = graph.GetNode(target.Id);
        if (restored.AdvancedSummary != LocalizationService.Shared.Get("Panels.AdvancedSummary", 0, 0, 0))
            throw new InvalidOperationException("Undo restored an obsolete advanced draft error.");
    }

    private static void VerifyConnectedAdvancedParameters(NodeDefinitionCatalog catalog, Guid typeId)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
        var kind = new GraphNodeKind(typeId.ToString("D"));
        var source = graph.CreateNode(kind);
        var target = graph.CreateNode(kind);
        var targetId = target.Id;
        var definition = target.Definition.Parameters.Single(p => p.Id == "value");
        graph.SetParameter(target, "value", JsonSerializer.SerializeToElement(4));
        graph.SelectNode(target);
        var provider = new ActiveGraphProvider(graph);
        using var first = new NodePropertiesPaneViewModel(provider);
        using var second = new NodePropertiesPaneViewModel(provider);
        second.TogglePin();
        var firstNotifications = 0;
        var secondNotifications = 0;
        first.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(first.VisibleParameters)) firstNotifications++; };
        second.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(second.VisibleParameters)) secondNotifications++; };
        if (first.VisibleParameters.Any(p => p.Id == "value") ||
            target.VisibleInlineParameters.Any(p => p.Id == "value"))
            throw new InvalidOperationException("Unconnected advanced parameters should be collapsed.");
        if (!graph.TryConnectNodes(source, target, out _, "value", "extra"))
            throw new InvalidOperationException("Advanced parameter connection fixture failed.");
        if (firstNotifications == 0 || secondNotifications == 0)
            throw new InvalidOperationException("Both inspectors must be notified when a parameter becomes connected.");
        AssertConnectedParameter(target, first, second, 4);
        if (target.IsDetailsExpanded || !target.ShowConnectedAdvancedInlineParameters ||
            !target.ConnectedAdvancedInlineParameters.Any(p => p.Id == "value"))
            throw new InvalidOperationException("Connected advanced values must remain visible even with node details closed.");
        target.IsDetailsExpanded = true;
        if (target.ShowConnectedAdvancedInlineParameters ||
            !target.VisibleInlineParameters.Any(p => p.Id == "value"))
            throw new InvalidOperationException("Connected advanced values must appear once in expanded node details.");
        target.IsDetailsExpanded = false;
        graph.DisconnectConnection(graph.Connections.Single());
        if (first.VisibleParameters.Any(p => p.Id == "value") || second.VisibleParameters.Any(p => p.Id == "value") ||
            target.VisibleInlineParameters.Any(p => p.Id == "value") || target.ShowConnectedAdvancedInlineParameters ||
            target.GetParameterValue(definition).GetDouble() != 4)
            throw new InvalidOperationException("Disconnect must collapse the advanced value without changing its fallback.");
        if (!graph.History.Undo()) throw new InvalidOperationException("Disconnect undo failed.");
        target = graph.GetNode(targetId);
        AssertConnectedParameter(target, first, second, 4);
        if (!target.ShowConnectedAdvancedInlineParameters)
            throw new InvalidOperationException("Restoring a connection must reveal its inline value.");
        if (!graph.History.Redo()) throw new InvalidOperationException("Disconnect redo failed.");
        target = graph.GetNode(targetId);
        if (first.VisibleParameters.Any(p => p.Id == "value") ||
            second.VisibleParameters.Any(p => p.Id == "value") ||
            target.VisibleInlineParameters.Any(p => p.Id == "value"))
            throw new InvalidOperationException("Redo must hide the disconnected advanced parameter.");
    }

    private static void AssertConnectedParameter(GraphNodeViewModel node, NodePropertiesPaneViewModel first,
        NodePropertiesPaneViewModel second, double expectedFallback)
    {
        var a = first.VisibleParameters.Single(p => p.Id == "value");
        var b = second.VisibleParameters.Single(p => p.Id == "value");
        var inline = node.VisibleInlineParameters.Single(p => p.Id == "value");
        if (!a.HasConnection || !b.HasConnection || !inline.HasConnection || a.CanEditValue || b.CanEditValue ||
            node.GetParameterValue(node.Definition.Parameters.Single(p => p.Id == "value")).GetDouble() != expectedFallback ||
            inline.InlineDisplayValue != LocalizationService.Shared.Get("Panels.AdvancedConnectedFallback", inline.DisplayValue))
            throw new InvalidOperationException("Connected advanced parameter visibility or fallback state is incorrect.");
    }

    private static void VerifyAdvancedRestore(NodeDefinitionCatalog catalog, Guid typeId)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
        var kind = new GraphNodeKind(typeId.ToString("D"));
        var source = graph.CreateNode(kind, 30, 50);
        var target = graph.CreateNode(kind, 450, 50);
        var group = graph.CreateNode(GraphNodeKind.GraphGroup, 30, 300);
        if (!graph.TryConnectNodes(source, target, out _, "value", "extra"))
            throw new InvalidOperationException("Advanced restore fixture connection failed.");
        var targetId = target.Id;
        var sourceId = source.Id;
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1100, Height = 700, Content = view };
        window.Show();
        try
        {
            if (!graph.EnterGraph(group)) throw new InvalidOperationException("Could not enter restore fixture group.");
            var refreshes = 0;
            var duringReset = -1;
            target.PropertyChanged += (_, e) =>
            {
                if (e.PropertyName == nameof(GraphNodeViewModel.VisibleInputPorts)) refreshes++;
            };
            graph.Connections.CollectionChanged += (_, _) =>
            {
                if (graph.Nodes.Contains(target)) duringReset = refreshes;
            };
            graph.NavigateToGraph(0);
            if (duringReset != 0 || refreshes != 1)
                throw new InvalidOperationException("Cached restore must refresh advanced presentation once, after connection replacement.");
            AssertAdvancedAnchors(window, view, graph, sourceId, targetId);

            graph.SetSelection([graph.GetNode(sourceId), graph.GetNode(targetId)]);
            var copy = graph.CreateSelectionSnapshot();
            graph.PasteSnapshot(copy, 30, 450);
            if (refreshes != 1)
                throw new InvalidOperationException("Pasting unrelated connections must not refresh existing advanced nodes.");
            var pasted = graph.Connections.Single(edge => edge.Source.Id != sourceId);
            AssertAdvancedAnchors(window, view, graph, pasted.Source.Id, pasted.Target.Id);
            if (!graph.History.Undo() || !graph.History.Redo())
                throw new InvalidOperationException("Advanced paste undo/redo failed.");
            pasted = graph.Connections.Single(edge => edge.Source.Id != sourceId);
            AssertAdvancedAnchors(window, view, graph, pasted.Source.Id, pasted.Target.Id);
            AssertAdvancedAnchors(window, view, graph, sourceId, targetId);
        }
        finally { window.Close(); }
    }

    private static void AssertAdvancedAnchors(Window window, GraphEditorView view, GraphWorkspaceViewModel graph,
        Guid sourceId, Guid targetId)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        var edge = graph.Connections.Single(c => c.Source.Id == sourceId && c.Target.Id == targetId);
        var nodeViews = view.GetVisualDescendants().OfType<GraphNodeView>().ToArray();
        var sourceView = nodeViews.Single(v => ReferenceEquals(v.DataContext, edge.Source));
        var targetView = nodeViews.Single(v => ReferenceEquals(v.DataContext, edge.Target));
        var output = sourceView.GetVisualDescendants().OfType<Control>().Single(c =>
            c.IsEffectivelyVisible && c.Tag is GraphOutputPortDefinition { Id: "extra" });
        var input = targetView.GetVisualDescendants().OfType<Control>().Single(c =>
            c.IsEffectivelyVisible && c.Tag is GraphInputPortDefinition { Id: "value" });
        var outputPoint = output.TranslatePoint(new Point(output.Bounds.Width / 2, output.Bounds.Height / 2), sourceView);
        var inputPoint = input.TranslatePoint(new Point(input.Bounds.Width / 2, input.Bounds.Height / 2), targetView);
        if (outputPoint is not { } a || inputPoint is not { } b ||
            Math.Abs(edge.StartX - edge.Source.DisplayX - a.X) > 1 ||
            Math.Abs(edge.StartY - edge.Source.DisplayY - a.Y) > 1 ||
            Math.Abs(edge.EndX - edge.Target.DisplayX - b.X) > 1 ||
            Math.Abs(edge.EndY - edge.Target.DisplayY - b.Y) > 1)
            throw new InvalidOperationException("An advanced connection is not anchored to its visible pins.");
    }
}
