using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.ComponentModel;
using Dock.Model.Mvvm.Controls;
using CommunityToolkit.Mvvm.Input;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed class NodeCatalogViewModel : Tool
{
    private readonly ActiveGraphProvider _activeGraph;
    private GraphWorkspaceViewModel? _observedGraph;
    private IReadOnlyList<NodeCatalogEntryViewModel> _entries;
    private GroupAssetCatalog? _groups;
    private NodeDefinitionCatalog? _definitions;
    private bool _lastIsReadOnly;
    private RendererJudge? _lastJudge;
    private string _searchText = string.Empty;

    private IReadOnlyList<NodeCatalogGroupViewModel> _groupsList = [];
    public IReadOnlyList<NodeCatalogGroupViewModel> Groups
    {
        get => _groupsList;
        private set
        {
            if (!SetProperty(ref _groupsList, value)) return;
            Rows = [.. value.SelectMany(group => group.Nodes.Prepend<object>(group))];
            OnPropertyChanged(nameof(Rows));
        }
    }
    /// <summary>The list as it is shown: each group, followed by its nodes.</summary>
    public IReadOnlyList<object> Rows { get; private set; } = [];
    public IRelayCommand RefreshCommand { get; }
    public string ProjectName => _definitions?.ProjectName ?? string.Empty;
    public string LoadWarnings => string.Join(Environment.NewLine,
        GraphNodeDefinition.LoadWarnings
            .Concat(string.IsNullOrEmpty(_definitions?.Warnings) ? [] : [_definitions.Warnings])
            .Concat(string.IsNullOrEmpty(_groups?.Warnings) ? [] : [_groups.Warnings]));

    public string SearchText
    {
        get => _searchText;
        set
        {
            if (SetProperty(ref _searchText, value ?? string.Empty))
            {
                RefreshGroups();
            }
        }
    }

    public NodeCatalogViewModel(ActiveGraphProvider activeGraph, GroupAssetCatalog? groups = null)
    {
        _activeGraph = activeGraph;
        _groups = groups;
        _definitions = activeGraph.Graph.NodeDefinitions;
        _entries = [];
        RefreshCommand = new RelayCommand(() =>
        {
            _definitions?.Refresh();
            _groups?.Refresh();
        });
        if (_groups is not null) _groups.Changed += (_, _) => RefreshEntries();
        if (_definitions is not null) _definitions.Changed += (_, _) => RefreshEntries();
        _activeGraph.PropertyChanged += OnActiveGraphChanged;
        ObserveGraph(_activeGraph.Graph);
        RefreshEntries();
        MessageLocalization.Observe(this, static catalog => catalog.RefreshEntries());
        var weakCatalog = new WeakReference<NodeCatalogViewModel>(this);
        EventHandler? favoritesChanged = null;
        favoritesChanged = (_, _) =>
        {
            if (weakCatalog.TryGetTarget(out var catalog)) catalog.RefreshGroups();
            else NodeFavoritesService.Shared.Changed -= favoritesChanged;
        };
        NodeFavoritesService.Shared.Changed += favoritesChanged;
    }

    private void OnActiveGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName != nameof(ActiveGraphProvider.Graph)) return;
        var previousDefinitions = _definitions;
        var graph = _activeGraph.Graph;
        ObserveGraph(graph);
        if (_entries.Count > 0 && ReferenceEquals(previousDefinitions, graph.NodeDefinitions) &&
            _lastIsReadOnly == graph.IsReadOnly && ReferenceEquals(_lastJudge, graph.RendererJudge) && !CreatabilityChanged(graph))
            return;
        RefreshEntries();
    }

    private void ObserveGraph(GraphWorkspaceViewModel graph)
    {
        if (_observedGraph is not null)
        {
            _observedGraph.PropertyChanged -= OnObservedGraphPropertyChanged;
            _observedGraph.Nodes.CollectionChanged -= OnObservedGraphCollectionChanged;
            _observedGraph.Breadcrumbs.CollectionChanged -= OnObservedGraphCollectionChanged;
        }
        _observedGraph = graph;
        _definitions = graph.NodeDefinitions;
        _observedGraph.PropertyChanged += OnObservedGraphPropertyChanged;
        _observedGraph.Nodes.CollectionChanged += OnObservedGraphCollectionChanged;
        _observedGraph.Breadcrumbs.CollectionChanged += OnObservedGraphCollectionChanged;
    }

    private void OnObservedGraphPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        // Each edit tells IsReadOnly, mostly without a change.
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsReadOnly) or nameof(GraphWorkspaceViewModel.RendererJudge) &&
                (_entries.Count == 0 || _lastIsReadOnly != _activeGraph.Graph.IsReadOnly || !ReferenceEquals(_lastJudge, _activeGraph.Graph.RendererJudge) || CreatabilityChanged(_activeGraph.Graph)) ||
            e.PropertyName == nameof(GraphWorkspaceViewModel.FoundEffectFiles) && sender is GraphWorkspaceViewModel graph &&
                !graph.FoundEffectFiles.SequenceEqual(_entries.Select(entry => entry.EffectPath).OfType<string>(), StringComparer.OrdinalIgnoreCase))
            RefreshEntries();
    }

    private void OnObservedGraphCollectionChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (_entries.Count > 0 && _lastIsReadOnly == _activeGraph.Graph.IsReadOnly &&
            !CreatabilityChanged(_activeGraph.Graph))
            return;
        RefreshEntries();
    }

    private bool CreatabilityChanged(GraphWorkspaceViewModel graph)
    {
        if (!graph.NamedNodePresets().SequenceEqual(_entries.Where(entry => entry.Preset is not null).Select(entry => entry.Preset!)))
            return true;
        foreach (var entry in _entries)
        {
            var group = entry.GroupAssetId is { } id ? _groups?.Assets.FirstOrDefault(asset => asset.Id == id) : null;
            if ((group is not null ? graph.CanCreateGroup(group.Graph, entry.Name, out _)
                    : graph.CanCreateNode(entry.GroupAssetId is not null ? GraphNodeKind.GraphGroup : new GraphNodeKind(entry.KindName), out _)) != entry.CanCreate)
                return true;
        }
        return false;
    }

    private void RefreshEntries()
    {
        var graph = _activeGraph.Graph;
        _lastIsReadOnly = graph.IsReadOnly;
        _lastJudge = graph.RendererJudge;
        _entries = BuildEntries(graph, _groups, _definitions);
        OnPropertyChanged(nameof(LoadWarnings));
        OnPropertyChanged(nameof(ProjectName));
        RefreshGroups();
    }

    internal static IReadOnlyList<NodeCatalogEntryViewModel> BuildEntries(
        GraphWorkspaceViewModel graph,
        GroupAssetCatalog? groups,
        NodeDefinitionCatalog? definitions)
    {
        var projectName = definitions?.ProjectName ?? string.Empty;
        return GraphConversionRegistry.Offered(definitions?.AvailableDefinitions ?? GraphNodeDefinition.AuthoringCore)
            .Select(definition =>
            {
                var canCreate = graph.CanCreateNode(definition.Kind, out var reason);
                return new NodeCatalogEntryViewModel(definition, projectName, canCreate, reason) { NotDrawn = graph.NotDrawnKind(definition) };
            })
            .Concat((groups?.CreatableAssets ?? []).Select(asset =>
            {
                var canCreate = graph.CanCreateGroup(asset.Graph, LocalizationService.Shared.GetNodeLabel(groups!.Metadata(asset.Id)?.NameKey, asset.Name), out var reason);
                return new NodeCatalogEntryViewModel(asset, groups, canCreate, reason) { NotDrawn = graph.NotDrawnGroup(asset.Graph) };
            }))
            // #180: the effects next to this project (Add Node ▸ Effects) become Effect nodes.
            .Concat(graph.EffectCatalogFiles().Select(path =>
            {
                var canCreate = graph.CanCreateNode(GraphNodeKind.SpawnableGroup, out var reason);
                return new NodeCatalogEntryViewModel(path, canCreate, reason);
            }))
            .Concat(graph.NamedNodePresets().Select(preset =>
            {
                var canCreate = graph.CanCreateNode(preset.NodeKind, out var reason);
                return new NodeCatalogEntryViewModel(preset, canCreate, reason) { NotDrawn = GraphNodeDefinition.Find(preset.NodeKind) is { } definition ? graph.NotDrawnKind(definition, parameters: preset.Parameters) : null };
            }))
            .ToArray();
    }

    internal static IReadOnlyList<NodeCatalogGroupViewModel> GroupEntries(
        IReadOnlyList<NodeCatalogEntryViewModel> entries, string search = "")
    {
        var trimmed = search.Trim();
        return entries.OrderByDescending(entry => entry.IsFavorite)
            .Where(entry => string.IsNullOrEmpty(trimmed) ||
                            entry.Name.Contains(trimmed, StringComparison.OrdinalIgnoreCase) ||
                            entry.OriginalName.Contains(trimmed, StringComparison.OrdinalIgnoreCase) ||
                            entry.KindName.Contains(trimmed, StringComparison.OrdinalIgnoreCase) ||
                            entry.QualifiedName.Contains(trimmed, StringComparison.OrdinalIgnoreCase) ||
                            entry.Namespace.Contains(trimmed, StringComparison.OrdinalIgnoreCase) ||
                            entry.Group.Contains(trimmed, StringComparison.OrdinalIgnoreCase) ||
                            entry.SearchTerms.Contains(trimmed, StringComparison.OrdinalIgnoreCase) ||
                            entry.ConversionDescription.Contains(trimmed, StringComparison.OrdinalIgnoreCase))
            .GroupBy(entry => entry.IsFavorite ? LocalizationService.Shared.Get("Editor.Favorites") : entry.Group)
            .Select(group => new NodeCatalogGroupViewModel(group.Key, group.ToArray()))
            .ToArray();
    }

    /// <summary>#562: nodes with exactly this name that cannot be added here, grey and with the reason, so that nobody thinks they do not exist.</summary>
    internal static IReadOnlyList<NodeCatalogEntryViewModel> NamedButNotHere(GraphWorkspaceViewModel graph, string search, IEnumerable<GraphNodeDefinition> definitions, string? projectName) =>
        search.Length == 0 ? [] : [.. definitions.Select(definition => (Definition: definition, Can: graph.CanCreateNode(definition.Kind, out var reason), Reason: reason))
            .Where(item => !item.Can && !string.IsNullOrEmpty(item.Reason))
            .Select(item => new NodeCatalogEntryViewModel(item.Definition, projectName, false, item.Reason))
            .Where(entry => string.Equals(entry.Name, search, StringComparison.OrdinalIgnoreCase) || string.Equals(entry.OriginalName, search, StringComparison.OrdinalIgnoreCase))
            .DistinctBy(entry => entry.Name)];

    private void RefreshGroups()
    {
        Groups = GroupEntries(_entries, SearchText);
    }
}

public sealed class NodeCatalogGroupViewModel(string name, IReadOnlyList<NodeCatalogEntryViewModel> nodes)
{
    public string Name { get; } = name;

    public IReadOnlyList<NodeCatalogEntryViewModel> Nodes { get; } = nodes;
}

public sealed class NodeCatalogEntryViewModel : ObservableObject
{
    public bool IsFavorite => NodeFavoritesService.Shared.Contains(DragIdentifier);
    public string FavoriteGlyph => IsFavorite ? "★" : "☆";
    private string? _favoriteError;
    public string FavoriteHelp => _favoriteError ?? LocalizationService.Shared.Get(IsFavorite ? "Editor.RemoveFavorite" : "Editor.AddFavorite");
    private IRelayCommand? _toggleFavorite;
    public IRelayCommand ToggleFavoriteCommand => _toggleFavorite ??= new RelayCommand(() =>
    {
        try { NodeFavoritesService.Shared.Toggle(DragIdentifier); _favoriteError = null; }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { _favoriteError = error.Message; }
        OnPropertyChanged(nameof(IsFavorite));
        OnPropertyChanged(nameof(FavoriteGlyph));
        OnPropertyChanged(nameof(FavoriteHelp));
    });
    public const string GroupPrefix = "liberafx-group:";
    public const string PolymorphicPrefix = "liberafx-polymorphic:";
    public const string PresetPrefix = "liberafx-preset:";
    public NamedNodePreset? Preset { get; }
    private static readonly Lazy<HashSet<string>> DuplicateEnumNames = new(() =>
        GraphEnumDefinition.All.Values
            .GroupBy(item => item.Name, StringComparer.OrdinalIgnoreCase)
            .Where(group => group.Count() > 1)
            .Select(group => group.Key)
            .ToHashSet(StringComparer.OrdinalIgnoreCase));

    public string Name { get; }
    public string OriginalName { get; }

    public string KindName { get; }

    public string Group { get; }
    public string Namespace { get; }
    public string QualifiedName { get; }
    public string DragIdentifier { get; }
    public string SearchTerms { get; } = string.Empty;
    public Guid? GroupAssetId { get; }
    public bool IsPolymorphic { get; }
    public bool CanCreate { get; }
    public string? UnavailableText => CanCreate ? null : ToolTipText;
    public double DisplayOpacity => CanCreate ? 1.0 : 0.4;
    public string ToolTipText { get; }
    /// <summary>The name first: a long one is cut in the list.</summary>
    public string NameAndToolTip => Name + Environment.NewLine + ToolTipText;
    /// <summary>#391: set when a checked renderer of the project does not draw it. It can be added all the same.</summary>
    public NotDrawnState? NotDrawn { get; init; }
    public string ConversionDescription { get; } = string.Empty;
    public bool HasConversions => ConversionDescription.Length != 0;

    public NodeCatalogEntryViewModel(GraphNodeDefinition definition, string? projectName = null,
        bool canCreate = true, string? unavailableReason = null)
    {
        CanCreate = canCreate;
        ToolTipText = canCreate || string.IsNullOrWhiteSpace(unavailableReason)
            ? LocalizationService.Shared.Get("Editor.DragNode")
            : unavailableReason;
        IsPolymorphic = GraphPolymorphism.TryFamily(definition.Kind, out var family);
        var text = LocalizationService.Shared;
        var isCore = GraphNodeDefinition.Core.Contains(definition);
        // #361: the first type of an input or output card stands for all its types; their names find it.
        var boundary = BoundaryTypes.TryFamily(definition.Kind, out var types) && types.Base == definition.Kind ? types : null;
        var labelKey = family?.DisplayNameKey ?? boundary?.DisplayNameKey ?? definition.DisplayNameKey;
        Name = text.GetNodeLabel(labelKey, boundary?.Name ?? definition.Name);
        SearchTerms = $"{text.GetNodeSearchTerms(labelKey, boundary?.Name ?? definition.Name)} " + (boundary is null ? "" : TypeSearchTerms(boundary)) +
                      $"{text.GetNodeSearchTerms(definition.GroupNameKey, definition.Group)} " +
                      (isCore ? text.GetEnglishOrDefault("Editor.CoreNodes", "Core") : projectName ?? definition.Namespace) +
                      // One number was called Float once, and other tools call it so.
                      (definition.Name.Contains("Scalar", StringComparison.Ordinal) ? " " + definition.Name.Replace("Scalar", "Float", StringComparison.Ordinal) : "") +
                      (definition.Keywords.Count > 0 ? " " + string.Join(" ", definition.Keywords) : "");
        OriginalName = definition.Name;
        KindName = definition.Kind.ToString();
        Namespace = definition.Namespace;
        QualifiedName = definition.QualifiedName;
        ConversionDescription = GraphConversionPresentation.Describe(definition);
        var source = isCore ? text.Get("Editor.CoreNodes") : projectName ?? definition.Namespace;
        Group = $"{source} / {LocalizationService.Shared.GetOrDefault(definition.GroupNameKey, definition.Group)}";
        if (GraphEnumBranchSchema.TryGetEnumDefinition(definition.Kind, out var enumeration))
        {
            var fallback = DuplicateEnumNames.Value.Contains(enumeration.Name)
                ? enumeration.QualifiedName : enumeration.Name;
            var typeKey = $"EnumBranches.Type.{enumeration.TypeId:D}";
            var typeName = text.GetNodeLabel(typeKey, fallback);
            Name = $"{Name} — {typeName}";
            var localizedTypeName = text.GetOrDefault(typeKey, fallback);
            Group = $"{Group} / {localizedTypeName}";
            SearchTerms = $"{SearchTerms} {text.GetNodeSearchTerms(typeKey, fallback)} {enumeration.Name} {enumeration.QualifiedName}";
        }
        DragIdentifier = (IsPolymorphic ? PolymorphicPrefix : "") + definition.Kind;
    }

    private static string TypeSearchTerms(BoundaryFamily family) => string.Concat(family.Variants.Select(definition =>
        LocalizationService.Shared.GetNodeSearchTerms(definition.DisplayNameKey, definition.Name) + " " + definition.TypeName + " " +
        (GraphEnumBranchSchema.TryGetEnumDefinition(definition.Kind, out var enumeration)
            ? LocalizationService.Shared.GetNodeSearchTerms($"EnumBranches.Type.{enumeration.TypeId:D}", enumeration.Name) + " " + enumeration.QualifiedName + " " : "")));

    // Add Node ▸ Field ▸ ◇ name (a World Field read preset to one Field) and
    // Add Node ▸ Topology ▸ ◆ name (a Direct Draw whose Direct Ribbon Renderer draws one topology) of this document.
    public NodeCatalogEntryViewModel(NamedNodePreset preset, bool canCreate = true, string? unavailableReason = null)
    {
        var text = LocalizationService.Shared;
        var field = preset.Kind == NamedNodePreset.Field;
        CanCreate = canCreate;
        ToolTipText = canCreate || string.IsNullOrWhiteSpace(unavailableReason) ? text.Get("Editor.DragNode") : unavailableReason;
        Preset = preset;
        DragIdentifier = PresetPrefix + preset.Identifier;
        if (preset.Kind == NamedNodePreset.Material)
        {
            // Add Node ▸ Procedural ▸ a built-in Procedural Material preset.
            Name = text.Get(ProceduralResourceSchema.MaterialPresetKey(preset.Name));
            if (canCreate) ToolTipText = text.Get(ProceduralResourceSchema.MaterialPresetKey(preset.Name) + ".Help");
            OriginalName = preset.Name;
            KindName = preset.NodeKind.Value;
            Namespace = "Procedural";
            QualifiedName = "Procedural." + preset.Name;
            Group = GraphNodeDefinition.Find(preset.NodeKind) is { } material
                ? $"{text.Get("Editor.CoreNodes")} / {text.GetOrDefault(material.GroupNameKey, material.Group)}" : "Procedural";
            SearchTerms = $"{preset.Name} {text.Get(ProceduralResourceSchema.MaterialPresetKey(preset.Name) + ".Search")} procedural material {Name}";
            return;
        }
        if (preset.Kind == NamedNodePreset.Bones)
        {
            Name = text.GetNodeLabel("PointSet.Preset.Bones", "Bones and Sockets");
            OriginalName = "Bones and Sockets";
            KindName = preset.NodeKind.Value;
            Namespace = "PointSet";
            QualifiedName = "PointSet.Bones";
            Group = $"{text.Get("Editor.CoreNodes")} / {text.GetOrDefault("PointSet.Group", "Point Sets")}";
            SearchTerms = $"{text.GetNodeSearchTerms("PointSet.Preset.Bones", OriginalName)} {text.GetNodeSearchTerms("PointSet.Group", "Point Sets")} " +
                          string.Join(" ", GraphNodeDefinition.Find(preset.NodeKind)?.Keywords ?? []);
            return;
        }
        if (preset.Kind == NamedNodePreset.Code)
        {
            Name = text.GetNodeLabel("Code.Name", "Code");
            if (canCreate) ToolTipText = text.Get("Code.Help");
            (OriginalName, KindName, Namespace, QualifiedName) = ("Code", preset.NodeKind.Value, "LiberaFx", "LiberaFx.Code");
            Group = GraphNodeDefinition.Find(preset.NodeKind) is { } group ? $"{text.Get("Editor.CoreNodes")} / {text.GetOrDefault(group.GroupNameKey, group.Group)}" : text.Get("Editor.CoreNodes");
            SearchTerms = $"{text.GetNodeSearchTerms("Code.Name", "Code")} {text.Get("Code.Search")}";
            return;
        }
        if (preset.Kind == NamedNodePreset.PostProcess)
        {
            var key = PostProcessModules.LabelKey(PostProcessModules.Find(preset.Name)!);
            Name = text.GetNodeLabel(key, preset.Name);
            OriginalName = preset.Name;
            KindName = preset.NodeKind.Value;
            Namespace = "PostProcess";
            QualifiedName = preset.Name;
            Group = $"{text.Get("Editor.CoreNodes")} / {text.Get("PostProcess.Group")}";
            SearchTerms = $"{text.GetNodeSearchTerms(key, preset.Name)} {text.GetNodeSearchTerms("PostProcess.Group", "Post Process")} {preset.Name}";
            return;
        }
        Name = (field ? "◇ " : "◆ ") + preset.Name;
        OriginalName = preset.Name;
        KindName = preset.NodeKind.Value;
        Namespace = field ? "Field" : "Topology";
        QualifiedName = Namespace + "." + preset.Name;
        Group = field ? text.GetOrDefault("Field.Group", "Field") : text.GetOrDefault("Topology.Group", "Topology");
        SearchTerms = field
            ? $"{preset.Name} field world {text.GetOrDefault("Editor.Node.CpuParticleWorldField", "World Field")}"
            : $"{preset.Name} topology ribbon trail direct draw {text.GetOrDefault("DirectDraw.Renderer.Ribbon", "Direct Ribbon Renderer")}";
        Preset = preset;
        DragIdentifier = PresetPrefix + preset.Identifier;
    }

    /// <summary>#180: an effect file (.lfxproj) placed as an Effect node; its drag payload is the full path.</summary>
    public NodeCatalogEntryViewModel(string effectPath, bool canCreate = true, string? unavailableReason = null)
    {
        var text = LocalizationService.Shared;
        CanCreate = canCreate;
        ToolTipText = canCreate || string.IsNullOrWhiteSpace(unavailableReason) ? effectPath : unavailableReason;
        Name = Path.GetFileNameWithoutExtension(effectPath);
        OriginalName = Name;
        KindName = GraphNodeKind.SpawnableGroup.Value;
        Namespace = "Effect";
        QualifiedName = "Effect." + Name;
        Group = text.Get("Effect.CatalogGroup");
        SearchTerms = $"{Name} effect lfxproj {text.GetNodeSearchTerms("Effect.CatalogGroup", "Effects")}";
        EffectPath = effectPath;
        DragIdentifier = effectPath;
    }

    public string? EffectPath { get; }

    public NodeCatalogEntryViewModel(GroupAsset asset, GroupAssetCatalog? catalog = null,
        bool canCreate = true, string? unavailableReason = null)
    {
        CanCreate = canCreate;
        ToolTipText = canCreate || string.IsNullOrWhiteSpace(unavailableReason)
            ? LocalizationService.Shared.Get("Editor.DragNode")
            : unavailableReason;
        var metadata = asset.Origin == GroupAssetOrigin.Standard ? catalog?.Metadata(asset.Id) : null;
        Name = LocalizationService.Shared.GetNodeLabel(metadata?.NameKey, asset.Name);
        OriginalName = asset.Name;
        KindName = "GraphGroup";
        Namespace = asset.Origin == GroupAssetOrigin.Standard ? "Standard" : "Project";
        QualifiedName = $"{Namespace}.{asset.Name}";
        Group = asset.Origin == GroupAssetOrigin.Standard
            ? $"{LocalizationService.Shared.Get("Modules.StandardLibrary")} / " +
              LocalizationService.Shared.GetOrDefault(metadata?.CategoryKey, "Modules")
            : LocalizationService.Shared.Get("Messages.ProjectGroups");
        var text = LocalizationService.Shared;
        var category = asset.Origin == GroupAssetOrigin.Standard
            ? $"{text.GetNodeSearchTerms("Modules.StandardLibrary", "Standard Library")} " +
              text.GetNodeSearchTerms(metadata?.CategoryKey, "Modules")
            : text.GetNodeSearchTerms("Messages.ProjectGroups", "Project Groups");
        SearchTerms = $"{text.GetNodeSearchTerms(metadata?.NameKey, asset.Name)} {category} {string.Join(" ", metadata?.Keywords ?? [])}";
        GroupAssetId = asset.Id;
        DragIdentifier = GroupPrefix + asset.Id.ToString("D");
    }
}
