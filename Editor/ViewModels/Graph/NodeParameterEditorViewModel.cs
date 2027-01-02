using System.Collections.Specialized;
using System.Globalization;
using System.Text.Json;
using Avalonia.Media;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class NodeParameterEditorViewModel : ObservableObject, IDisposable
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly GraphNodeViewModel _node;
    private readonly NodeParameterDefinition _definition;
    private readonly GroupExposedItem? _exposed;
    private readonly string? _exposedDescriptionKey;
    private readonly Func<bool> _isCurrentInspectorTarget;
    private readonly bool _hasInspectorTargetGuard;
    private readonly AssetBrowserCoordinator? _assetBrowser;
    private string _status = string.Empty;
    private bool _disposed;
    private GraphConnectionViewModel? _shownConnection;
    private bool _shownReadOnly;

    public string Name => IsMaterialSlot ? LocalizationService.Shared.Get("Resources.MaterialSlot", MaterialSlot) :
        _exposed is { Category.Length: > 0 } item
        ? $"{item.Category} / {_definition.Name}"
        : LocalizationService.Shared.GetOrDefault(_definition.DisplayNameKey, _definition.Name);
    public string Description => _exposed is { } item
        ? LocalizationService.Shared.GetOrDefault(_exposedDescriptionKey, item.Description)
        : _definition.DisplayNameKey is { } key ? LocalizationService.Shared.GetOrDefault(key + "Help", Name) : Name;
    private string? Hint => IsMaterialSlot ? null : LocalizationService.Shared.GetHint(_definition.DisplayNameKey, _definition.Hint);
    // Why a number of a Field card has no pin (docs/design/field-inputs.md).
    private string? WhyFixed => LiberaFx.Converter.Cpu.WorldFieldTable.FixedNumberKey(_node.Definition.Kind.Value, _definition.Id) is { } why
        ? LocalizationService.Shared.Get("Field.Fixed." + why) : null;
    /// <summary>The tooltip of the name: the whole name, for one that is cut, with its type or range, and the help.</summary>
    public string NameTip => ParameterNames.Full(Name, Hint) + (Description.Length > 0 && Description != Name ? Environment.NewLine + Description : "") +
        (WhyFixed is { } why ? Environment.NewLine + why : "");
    /// <summary>What a screen reader says after the name.</summary>
    public string HelpText => string.Join(Environment.NewLine, new[] { Hint, Description != Name ? Description : null, WhyFixed }.Where(text => !string.IsNullOrEmpty(text)));
    /// <summary>False for a value of an image node that its other choices do not use (the octaves of a Perlin noise).</summary>
    public bool IsInUse => _exposed is not null || _node.BaseDefinition.PixelOperator is null || IsEnabled;
    public string Type => _definition.Type;
    public string Id => _definition.Id;
    public bool IsAdvanced => _definition.Advanced;
    private int MaterialSlot => RenderNodeSchema.TryGetMaterialSlot(Id, out var slot) ? slot : -1;
    public bool IsMaterialSlot => _exposed is null && RenderNodeSchema.IsRenderNode(_node.Definition) && MaterialSlot >= 0;
    private GraphConnectionViewModel? InputConnection => _exposed is not null ? null : _graph.Connections.FirstOrDefault(connection =>
        connection.Target == _node && (connection.TargetPortId == Id ||
        connection.TargetPortId is null && _node.Definition.InputPorts is null && _node.Definition.Parameters.Count == 1));
    /// <summary>A wire that somebody drew. The one of a formula is part of the field.</summary>
    public bool HasConnection => InputConnection is { Source.IsExpressionNode: false };
    public bool IsNodeLocked => _node.IsLocked;
    public bool IsParameterLocked => _node.IsParameterLocked(Id);
    public bool IsEffectiveLocked => IsNodeLocked || IsParameterLocked;
    public bool CanEditValue => IsEnabled && !HasConnection && !IsEffectiveLocked && !_graph.IsReadOnly;
    public bool CanToggleParameterLock => !IsNodeLocked && !_graph.IsReadOnly && _graph.Nodes.Contains(_node);
    public EditorIcon ConnectionIcon => HasConnection ? EditorIcon.Link : EditorIcon.Disconnect;
    public EditorIcon LockIcon => IsEffectiveLocked ? EditorIcon.Lock : EditorIcon.Unlock;
    public bool IsResourceParameter => _assetBrowser is not null && _exposed is null && Type == "string" &&
        ResourceAssignment.TargetForParameter(_node, Id) is not null;
    public bool CanRevealResource
    {
        get
        {
            if (!IsResourceParameter || Value.ValueKind != JsonValueKind.String ||
                string.IsNullOrWhiteSpace(Value.GetString())) return false;
            try
            {
                EngineAssetPath.Validate(Value.GetString()!);
                return true;
            }
            catch (ArgumentException) { return false; }
        }
    }
    public bool CanReset => !HasConnection && !IsEffectiveLocked && !_graph.IsReadOnly &&
        (_exposed is null || IsCurrentInspectorTarget()) && (_graph.Nodes.Contains(_node) ||
        _exposed is not null && ReferenceEquals(_graph.ContainingSpawnable, _node)) && (_exposed is { } item
        ? _node.GroupOverrides?.Any(value => value.ItemId == item.Id) == true
        : !NodeParameter.ValuesEqual(Value, _definition.DefaultValue));
    public IRelayCommand DisconnectCommand { get; }
    public IRelayCommand ToggleLockCommand { get; }
    public IRelayCommand ResetCommand { get; }
    public IRelayCommand PublishCommand { get; }
    public bool ShowPublish => !IsMaterialSlot && _exposed is null && (_graph.CanPublishGroupParameter(_node, Id) || ExposesPin);
    private bool ExposesPin => _exposed is null && _graph.CanExposePin(_node, Id);
    /// <summary>#114: the value of an image node is a pin of its Texture or Material.</summary>
    public bool IsPinExposed => ExposesPin && ProceduralGraph.IsExposed(_node.Parameters, Id);
    public string DisconnectHint => LocalizationService.Shared.Get("Panels.DisconnectParameter", Name);
    public string ConnectionHint => LocalizationService.Shared.Get(
        HasConnection ? "Panels.DisconnectParameter" : "Panels.ParameterNotConnected", Name);
    public string LockHint => LocalizationService.Shared.Get(
        IsNodeLocked ? "Panels.ParameterLockedByNode" :
        IsParameterLocked ? "Panels.UnlockParameter" : "Panels.LockParameter", Name);
    public string ResetHint => LocalizationService.Shared.Get("Panels.ResetParameter", Name);
    public string PublishHint => ExposesPin ? LocalizationService.Shared.Get(IsPinExposed ? "Procedural.HidePinHelp" : "Procedural.ExposePinHelp")
        : LocalizationService.Shared.Get("Panels.PublishGroupParameter", Name);
    public string BrowseResourceHint => LocalizationService.Shared.Get("Resources.BrowseParameter");
    public string RevealResourceHint => LocalizationService.Shared.Get("Resources.RevealParameter");
    public NodeParameterEditorDefinition? Editor => _definition.Editor;
    public IReadOnlyList<NodeParameterChoice> StringChoices => IsVariableChoice ? VariableChoices() : IsAttributeChoice ? AttributeChoices() : IsGroupChoice ? GroupChoices() : IsTopologyChoice ? TopologyChoices() : IsFieldChoice ? FieldChoices() : IsPointSetChoice ? PointSetChoices() : IsEventSourceChoice ? EventSourceChoices() : IsEventNameChoice ? EventNameChoices() : IsSharedNameChoice ? SharedNameChoices() : (_definition.Editor?.Choices ?? [])
        .Select(choice => choice with { Name = Id == MathPrecision.ParameterId && choice.Value.Length == 0 && MathPrecision.IsNode(_node.BaseDefinition.Kind)
            ? LocalizationService.Shared.Get("ScalarMath.Precision.ProjectIs", GraphNodeViewModel.MathPrecisionName(MathPrecision.Current))
            : LocalizationService.Shared.GetOrDefault(choice.DisplayNameKey, choice.Name) }).ToArray();
    /// <summary>#526: names that mean something to LIBERA FX, for a field where any name can stand: what the engine's post process reads.</summary>
    public IReadOnlyList<NodeParameterChoice> NameOffers => _exposed is null && Id == "name" && _node.BaseDefinition.Kind == GraphNodeKind.OutputProperty && _graph.IsRootGraph
        ? [.. PostProcessModules.Properties.Select(property => new NodeParameterChoice(property.Name, LocalizationService.Shared.Get(PostProcessModules.LabelKey(property))))] : [];
    /// <summary>The text of a Text card (#116) is edited in its dialog; null for every other parameter.</summary>
    internal LiberaFx.Views.PointSets.TextCardEditor? CreateTextCardEditor() => _exposed is null && GraphWorkspaceViewModel.IsText(_node.BaseDefinition.Kind) &&
        Id == LiberaFx.Converter.Cpu.TextPointSource.TextParameter ? new(_graph, _node) : null;

    /// <summary>The Shape and the Pick of Emit from Shape (#192) have an editor of their own; null for every other parameter.</summary>
    internal LiberaFx.Views.Graph.EmitShapeEditor? CreateEmitShapeEditor()
    {
        if (_exposed is not null || _node.Definition.TypeName != LiberaFx.Converter.Cpu.EmitShapes.NodeKind || Id is not ("pointSet" or "pick")) return null;
        string Of(string id) => _node.GetParameterValue(_node.Definition.Parameters.First(value => value.Id == id)).GetString() ?? "";
        void Set(string id, string value) => _graph.SetParameter(_node, id, JsonSerializer.SerializeToElement(value));
        return new(_graph, new(() => (Of("pointSet"), Of("pick")), name => Set("pointSet", name), pick => Set("pick", pick),
            (root, name, pick) => GraphWorkspaceViewModel.WithParameters(root, _node.Id, [new("pointSet", "string", JsonSerializer.SerializeToElement(name)),
                .. pick is null ? Array.Empty<NodeParameterSnapshot>() : [new("pick", "string", JsonSerializer.SerializeToElement(pick))]]),
            () => CanEditValue), shape: Id == "pointSet", pick: Id == "pick");
    }

    public string StringChoice
    {
        get => IsSharedNameChoice ? SharedNameChoice : Value.GetString() ?? "";
        set
        {
            if (IsSharedNameChoice) ChooseSharedName(value);
            else if (StringChoices.Any(choice => choice.Value == value))
                SetValue(JsonSerializer.SerializeToElement(value));
        }
    }

    // A Ribbon renderer's topology or a Constraint Solver's links (#193): none, or one of the document's ◆ topologies.
    private bool IsTopologyChoice => _exposed is null && (RibbonRendererSchema.Is(_node.Definition.Kind) && Id == TopologyLayer.DrawParameter ||
        _node.Definition.TypeName is "CpuParticleConstraintSolver" or "PointSetConstrain" && Id is "stretchTopology" or "bendTopology");

    // The Field that pushes a Constrain Points card's points (#193) or a fluid (#455): none, or one its graph can read.
    private bool IsFieldChoice => _exposed is null && (_node.Definition.TypeName is "PointSetConstrain" or "CollideField" && Id == "field" ||
        _node.Definition.TypeName is "Fluid2D" or "Fluid3D" && Id == LiberaFx.Converter.Cpu.FluidPushes.Pin);

    /// <summary>The names to choose from may be others now, though this parameter is the same.</summary>
    internal void RefreshNameChoices()
    {
        if (IsVariableChoice || IsAttributeChoice || IsGroupChoice || IsTopologyChoice || IsFieldChoice || IsPointSetChoice || IsEventSourceChoice)
            OnPropertyChanged(nameof(StringChoices));
    }

    private IReadOnlyList<NodeParameterChoice> FieldChoices()
    {
        var names = _graph.Document.ReadableFieldNames(_node.Id).ToList();
        var current = Value.ValueKind == JsonValueKind.String ? Value.GetString() ?? "" : "";
        if (current.Length > 0 && !names.Contains(current, StringComparer.Ordinal)) names.Add(current); // kept, so it can be seen and changed
        return [new NodeParameterChoice("", LocalizationService.Shared.Get("PointSet.None")), .. names.Select(name => new NodeParameterChoice(name, "◇ " + name))];
    }

    // A Point Set Sample / Point Set Info's Point Set: one of the Attribute Graph's Point Set Outputs.
    private bool IsPointSetChoice => _exposed is null && _node.Definition.TypeName is "PointSet" or "PointSetSample" or "EmitFromShape" or "PointSetInfo" or "PointSetCount" or "BurstPerEvent" or "EventOfParticle" or "PointSetCurveSample" or "PointSetCurveFollow" or ProceduralGeometryGraph.CopyKind or ProceduralGeometryGraph.SweepKind or ProceduralGeometryGraph.RevolveKind or ProceduralGeometryGraph.MeshKind or ProceduralGeometryGraph.FillKind or PictureLineSource.Kind or "TopologySurfaceEdges" && Id == "pointSet" ||
        _exposed is null && (_node.Definition.TypeName == "PointSetSample" && Id == "fitTo" || _node.Definition.TypeName == ProceduralGeometryGraph.FillKind && ProceduralGeometryGraph.MoreLines.Contains(Id));

    // #225, #359: Render Particle Custom and the attribute cards of a CPU stage name one of their particle's attributes.
    private bool IsAttributeChoice => _exposed is null && (RenderParticleCustomSchema.Is(_node.Definition.Kind) || ParticleAttributeSchema.IsUse(_node.Definition.Kind)) &&
        Id == RenderParticleCustomSchema.Attribute;

    // #359: Read Variable and Set Variable name one of the Variable cards of their own graph.
    private bool IsVariableChoice => _exposed is null && VariableSchema.IsUse(_node.Definition.Kind) && Id == VariableSchema.Name;

    private IReadOnlyList<NodeParameterChoice> VariableChoices()
    {
        var names = _graph.VariableNames().ToList();
        var current = Value.ValueKind == JsonValueKind.String ? Value.GetString() ?? "" : "";
        if (current.Length > 0 && !names.Contains(current, StringComparer.Ordinal)) names.Add(current); // kept, so it can be seen and changed
        return [new NodeParameterChoice("", LocalizationService.Shared.Get("Variable.Choice.None")), .. names.Select(name => new NodeParameterChoice(name, name))];
    }

    private IReadOnlyList<NodeParameterChoice> AttributeChoices()
    {
        var choices = new List<NodeParameterChoice> { new("", LocalizationService.Shared.Get("RenderGraph.Attribute.None")) };
        if (_graph.RenderedGpuProgram is { } program)
            choices.AddRange(RenderParticleCustomSchema.Choices(program).Select(attribute => new NodeParameterChoice(attribute.Id, $"{attribute.Id} ({attribute.Type})")));
        else
            choices.AddRange(_graph.ParticleAttributes().Select(attribute => new NodeParameterChoice(attribute.Name, $"{attribute.Name} ({VariableSchema.TypeName(attribute.Type)})")));
        var current = Value.ValueKind == JsonValueKind.String ? Value.GetString() ?? "" : "";
        if (choices.All(choice => choice.Value != current)) choices.Add(new(current, current)); // kept, so it can be seen and changed
        return choices;
    }

    // #524: the Group of a neighbour rule is an attribute of the particles that flow into it.
    private bool IsGroupChoice => _exposed is null && Id == TopologyLayer.GroupParameter && TopologyLayer.IsNeighbourRule(_node.Definition.Kind);

    private IReadOnlyList<NodeParameterChoice> GroupChoices()
    {
        var names = TopologyLayer.GroupAttributes(_graph.Document.CreateSnapshot(), _node.Id).ToList();
        var current = Value.ValueKind == JsonValueKind.String ? Value.GetString() ?? "" : "";
        if (current.Length > 0 && !names.Contains(current, StringComparer.Ordinal)) names.Add(current); // kept, so it can be seen and changed
        return [new NodeParameterChoice("", LocalizationService.Shared.Get("Topology.JoinAttribute.None")), .. names.Select(name => new NodeParameterChoice(name, name))];
    }

    private IReadOnlyList<NodeParameterChoice> PointSetChoices()
    {
        var names = _graph.Document.PointSetNames().ToList();
        var current = Value.ValueKind == JsonValueKind.String ? Value.GetString() ?? "" : "";
        if (current.Length > 0 && !names.Contains(current, StringComparer.Ordinal)) names.Add(current); // kept, so it can be seen and changed
        return [new NodeParameterChoice("", LocalizationService.Shared.Get("PointSet.None")), .. names.Select(name => new NodeParameterChoice(name, "▲ " + name))];
    }

    // Event Points' source: a particle system, for Broken links (#193) also a Point Set with Constrain Points, for Spray (#399) a water.
    private bool IsEventSourceChoice => _exposed is null && _node.Definition.TypeName == "PointSetEvents" && Id == "system";

    private IReadOnlyList<NodeParameterChoice> EventSourceChoices()
    {
        var events = _node.Definition.Parameters.FirstOrDefault(parameter => parameter.Id == "events") is { } choice
            ? _node.GetParameterValue(choice).GetString() ?? "" : "";
        var names = _graph.Document.EventSourceNames(events).ToList();
        var current = Value.ValueKind == JsonValueKind.String ? Value.GetString() ?? "" : "";
        if (current.Length > 0 && !names.Contains(current, StringComparer.Ordinal)) names.Add(current); // kept, so it can be seen and changed
        return [new NodeParameterChoice("", LocalizationService.Shared.Get("PointSet.None")), .. names.Select(name => new NodeParameterChoice(name, name))];
    }

    // #347: Event Points read the events of one name, of those that the system's Emit Events fire.
    private bool IsEventNameChoice => _exposed is null && _node.Definition.TypeName == "PointSetEvents" && Id == LiberaFx.Converter.Cpu.EventNames.Parameter;

    private IReadOnlyList<NodeParameterChoice> EventNameChoices()
    {
        var system = _node.Definition.Parameters.FirstOrDefault(parameter => parameter.Id == "system") is { } choice
            ? _node.GetParameterValue(choice).GetString() ?? "" : "";
        var names = _graph.Document.EventNames(system).ToList();
        var current = Value.ValueKind == JsonValueKind.String ? Value.GetString() ?? "" : "";
        if (current.Length > 0 && !names.Contains(current, StringComparer.Ordinal)) names.Add(current); // kept, so it can be seen and changed
        return [new NodeParameterChoice("", LocalizationService.Shared.Get("PointSet.EventName.Any")), .. names.Select(name => new NodeParameterChoice(name, name))];
    }

    private IReadOnlyList<NodeParameterChoice> TopologyChoices()
    {
        // A Constraint of a particle's Connect links with a ◆ above it (#469).
        var names = (_graph.ConstraintChoices(_graph.CurrentGraphPath) ?? _graph.Document.TopologyNames()).ToList();
        var current = Value.ValueKind == JsonValueKind.String ? Value.GetString() ?? "" : "";
        if (current.Length > 0 && !names.Contains(current, StringComparer.Ordinal)) names.Add(current); // kept, so it can be seen and changed
        return [new NodeParameterChoice("", LocalizationService.Shared.Get("Ribbon.TopologyNone")),
            .. names.Select(name => new NodeParameterChoice(name, "◆ " + name))];
    }
    public bool IsEnabled
    {
        get
        {
            if (_exposed is null && _node.Definition.TypeName == "CpuParticleSpriteDraw" &&
                Id is "textureSource" or "assetPath" &&
                _graph.Connections.Any(c => c.Target == _node && c.TargetPortId == "material"))
            {
                return false;
            }
            bool IsMet(NodeParameterDefinition value)
            {
                if (value.EnabledWhen is not { } condition) return true;
                var dependency = _node.Definition.Parameters.FirstOrDefault(item => item.Id == condition.Parameter);
                // A switch that this choice does not have counts as off, and a name that is not shown as empty.
                return dependency is not null && condition.IsMet(_node.GetParameterValue(dependency)) && (dependency.Type != "bool" && !condition.Negate || IsMet(dependency));
            }
            return IsMet(_definition);
        }
    }
    public IReadOnlyList<GraphEnumValue> EnumValues
    {
        get
        {
            if (!GraphEnumDefinition.TryGetTypeId(Type, out var id) ||
                !GraphEnumDefinition.All.TryGetValue(id, out var definition)) return [];
            var current = Value.GetInt32();
            var values = definition.Values.Select(item => item with
                { Name = LocalizationService.Shared.GetOrDefault(item.DisplayNameKey, item.Name) }).ToArray();
            return values.Any(item => item.Value == current)
                ? values
                : values.Append(new GraphEnumValue(current, LocalizationService.Shared.Get("Messages.UnknownEnumValue", current))).ToArray();
        }
    }
    public int EnumValue
    {
        get => Value.GetInt32();
        set => SetValue(JsonSerializer.SerializeToElement(value));
    }
    public string Status
    {
        get => _status.StartsWith("Messages.", StringComparison.Ordinal)
            ? LocalizationService.Shared.Get(_status) : _status;
        private set
        {
            if (SetProperty(ref _status, value) && IsAdvanced)
                _node.SetAdvancedEditorStatus(this, value);
        }
    }
    public string JsonValue => Value.GetRawText();
    internal JsonElement InspectorValue => Value.Clone();
    public string DisplayValue => Type switch
    {
        "vector2" => $"({X}, {Y})",
        "vector3" => $"({X}, {Y}, {Z})",
        "vector4" => $"({X}, {Y}, {Z}, {W})",
        "color" => $"({X}, {Y}, {Z}, {W})",
        _ when GraphEnumDefinition.TryGetTypeId(Type, out _) =>
            EnumValues.FirstOrDefault(item => item.Value == EnumValue)?.Name ?? ValueText,
        _ => ValueText
    };
    public string InlineDisplayValue => IsAdvanced && HasConnection
        ? LocalizationService.Shared.Get("Panels.AdvancedConnectedFallback", DisplayValue)
        : DisplayValue;
    private JsonElement Value => _node.ConstantKind is not null ? ConstantNumbers() : _exposed is { } item
        ? _node.GroupOverrides?.FirstOrDefault(value => value.ItemId == item.Id)?.Components[0].Value ?? _definition.DefaultValue
        : _node.GetParameterValue(_definition);

    public double NumericValue
    {
        get => Value.GetDouble();
        set
        {
            if (!double.IsFinite(value)) return;
            if (Type == "int")
            {
                if (value < int.MinValue || value > int.MaxValue) return;
                SetValue(JsonSerializer.SerializeToElement((int)Math.Round(value)));
            }
            else if (Type == "float")
                SetValue(JsonSerializer.SerializeToElement(value));
        }
    }

    public NodeParameterEditorViewModel(GraphWorkspaceViewModel graph, GraphNodeViewModel node,
        NodeParameterDefinition definition, GroupExposedItem? exposed = null, Func<bool>? isCurrentInspectorTarget = null,
        string? exposedDescriptionKey = null, AssetBrowserCoordinator? assetBrowser = null)
    {
        _graph = graph;
        _node = node;
        _definition = definition;
        _exposed = exposed;
        _exposedDescriptionKey = exposedDescriptionKey;
        _assetBrowser = assetBrowser;
        _hasInspectorTargetGuard = isCurrentInspectorTarget is not null;
        _isCurrentInspectorTarget = isCurrentInspectorTarget ?? (() =>
            _graph.Nodes.Contains(_node) && ReferenceEquals(_graph.SelectedNode, _node));
        DisconnectCommand = new RelayCommand(() =>
        {
            if (_hasInspectorTargetGuard && !IsCurrentInspectorTarget()) return;
            if (InputConnection is { } connection) _graph.DisconnectConnection(connection);
            Refresh();
        }, () => HasConnection);
        ToggleLockCommand = new RelayCommand(() =>
        {
            if ((_hasInspectorTargetGuard || _exposed is not null) && !IsCurrentInspectorTarget()) return;
            _graph.SetParameterLocked(_node, Id, !IsParameterLocked);
            Refresh();
        }, () => CanToggleParameterLock);
        ResetCommand = new RelayCommand(() =>
        {
            if ((_hasInspectorTargetGuard || _exposed is not null) && !IsCurrentInspectorTarget()) return;
            if (_exposed is { } item) _graph.ResetGroupInstanceValue(_node, item.Id);
            else SetValue(_definition.DefaultValue);
            Refresh();
        }, () => CanReset);
        PublishCommand = new RelayCommand(() =>
        {
            if (_hasInspectorTargetGuard && !IsCurrentInspectorTarget()) return;
            try
            {
                if (ExposesPin) _graph.SetPinExposed(_node, Id, !IsPinExposed);
                else _graph.PublishGroupParameter(_node, Id);
                Refresh();
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or
                                       InvalidOperationException or ArgumentException)
            { Reject(MessageLocalization.Error(ex.Message)); }
        }, () => ShowPublish);
        MessageLocalization.Observe(this, static editor => editor.Refresh());
        (_shownConnection, _shownReadOnly) = (InputConnection, _graph.IsReadOnly);
        if (_exposed is null) _graph.Connections.CollectionChanged += OnGraphConnectionsChanged;
        AttachEngineAssets();
        if (_exposed is null) AttachFormula();
    }

    public string ValueText
    {
        get => Type switch
        {
            "float" => NumberText.Show(Value.GetDouble(), CultureInfo.CurrentCulture, _definition.Whole),
            "int" => Value.GetInt32().ToString(CultureInfo.CurrentCulture),
            "string" => Value.GetString() ?? string.Empty,
            // The picture of a comment is chosen on its card; its letters say nothing.
            "commentImage" => Value.GetString() is { Length: > 0 } picture ? LocalizationService.Shared.Get("Comments.Picture", (picture.Length * 3L / 4 + 1023) / 1024) : LocalizationService.Shared.Get("Comments.NoPicture"),
            _ => JsonValue
        };
        set
        {
            if (Type == "commentImage" || TakeFormula(value)) return;
            if (Type == "string")
                SetValue(JsonSerializer.SerializeToElement(value ?? string.Empty));
            else if (Type == "int" && int.TryParse(value, NumberStyles.Integer, CultureInfo.CurrentCulture, out var integer))
                SetValue(JsonSerializer.SerializeToElement(integer));
            else if (Type == "float" && NumberText.Read(value, Value.GetDouble(), CultureInfo.CurrentCulture, out var number))
                SetValue(JsonSerializer.SerializeToElement(number));
            else if (Type is not ("float" or "int"))
                SetJsonValue(value);
            else
                Reject("Messages.EnterValidNumber");
        }
    }

    /// <summary>The text that <see cref="ValueText"/> has for this number.</summary>
    public string TextFor(double value) => Type == "int" ? value.ToString("0", CultureInfo.CurrentCulture) : NumberText.Show(value, CultureInfo.CurrentCulture, _definition.Whole);

    public bool BoolValue
    {
        get => Value.GetBoolean();
        set => SetValue(JsonSerializer.SerializeToElement(value));
    }

    public string X { get => Component(0); set => SetComponent(0, value); }
    public string Y { get => Component(1); set => SetComponent(1, value); }
    public string Z { get => Component(2); set => SetComponent(2, value); }
    public string W { get => Component(3); set => SetComponent(3, value); }

    public RgbaColor ColorComponents
    {
        get
        {
            var components = Value.EnumerateArray().Select(item => item.GetDouble()).ToArray();
            return new RgbaColor(components[0], components[1], components[2], components[3]);
        }
    }
    public Color ColorValue => ColorComponents.Preview;

    public bool SetJsonValue(string? json)
    {
        try
        {
            using var document = JsonDocument.Parse(json ?? string.Empty);
            return SetValue(document.RootElement);
        }
        catch (JsonException)
        {
            Reject("Messages.EnterValidJson");
            return false;
        }
    }

    internal bool IsCurrentInspectorTarget() =>
        _isCurrentInspectorTarget();

    internal bool TrySetInspectorValue(JsonElement value) =>
        IsCurrentInspectorTarget() && SetValue(value);

    public void OpenResourceBrowser()
    {
        if (!CanEditValue || !IsResourceParameter || !IsCurrentInspectorTarget() || _assetBrowser is null) return;
        if (_assetBrowser.MainDocumentFor(_graph) is not { } document)
        {
            Status = "Messages.AssetSelectionStale";
            return;
        }
        var target = ResourceAssignment.TargetForParameter(_node, Id);
        var assetClass = ResourceAssignment.AssetClassForParameter(_node, Id);
        if (target is null || assetClass is null) return;
        if (_assetBrowser.BeginForParameter(
                document, _graph, _node, Id, target, assetClass,
                IsCurrentInspectorTarget) is null)
        {
            Status = "Messages.AssetSelectionStale";
            return;
        }
        _assetBrowser.Open();
    }

    public void RevealResource()
    {
        if (!CanRevealResource || !IsCurrentInspectorTarget() || _assetBrowser is null ||
            _assetBrowser.MainDocumentFor(_graph) is not { } document ||
            ResourceAssignment.TargetForParameter(_node, Id) is not { } target ||
            ResourceAssignment.AssetClassForParameter(_node, Id) is not { } assetClass) return;
        var path = Value.GetString()!;
        var request = _assetBrowser.BeginForParameter(document, _graph, _node, Id, target, assetClass,
            IsCurrentInspectorTarget, revealOnly: true);
        if (request is null)
        {
            Status = "Messages.AssetSelectionStale";
            return;
        }
        _assetBrowser.Open();
        _ = _assetBrowser.RevealAsync(request, path);
    }

    public void SetColor(Color color) => SetValue(JsonSerializer.SerializeToElement(
        new[] { color.R / 255.0, color.G / 255.0, color.B / 255.0, color.A / 255.0 }));
    public void SetColor(RgbaColor color) => SetValue(JsonSerializer.SerializeToElement(color.Components));

    public void Refresh()
    {
        (_shownConnection, _shownReadOnly) = (InputConnection, _graph.IsReadOnly);
        OnPropertyChanged(nameof(Name));
        OnPropertyChanged(nameof(Description));
        OnPropertyChanged(nameof(NameTip));
        OnPropertyChanged(nameof(HelpText));
        OnPropertyChanged(nameof(ValueText));
        OnPropertyChanged(nameof(DisplayValue));
        OnPropertyChanged(nameof(IsEnabled));
        OnPropertyChanged(nameof(HasConnection));
        OnPropertyChanged(nameof(IsNodeLocked));
        OnPropertyChanged(nameof(IsParameterLocked));
        OnPropertyChanged(nameof(IsEffectiveLocked));
        OnPropertyChanged(nameof(CanEditValue));
        OnPropertyChanged(nameof(CanToggleParameterLock));
        OnPropertyChanged(nameof(ConnectionIcon));
        OnPropertyChanged(nameof(ConnectionHint));
        OnPropertyChanged(nameof(LockIcon));
        OnPropertyChanged(nameof(LockHint));
        OnPropertyChanged(nameof(IsResourceParameter));
        OnPropertyChanged(nameof(CanRevealResource));
        OnPropertyChanged(nameof(BrowseResourceHint));
        OnPropertyChanged(nameof(RevealResourceHint));
        OnPropertyChanged(nameof(CanReset));
        OnPropertyChanged(nameof(DisconnectHint));
        OnPropertyChanged(nameof(ResetHint));
        OnPropertyChanged(nameof(PublishHint));
        OnPropertyChanged(nameof(ShowPublish));
        OnPropertyChanged(nameof(IsPinExposed));
        RefreshEngineAssets();
        DisconnectCommand.NotifyCanExecuteChanged();
        ToggleLockCommand.NotifyCanExecuteChanged();
        ResetCommand.NotifyCanExecuteChanged();
        PublishCommand.NotifyCanExecuteChanged();
        OnPropertyChanged(nameof(EnumValues));
        OnPropertyChanged(nameof(EnumValue));
        OnPropertyChanged(nameof(StringChoices));
        OnPropertyChanged(nameof(StringChoice));
        OnPropertyChanged(nameof(NumericValue));
        OnPropertyChanged(nameof(JsonValue));
        OnPropertyChanged(nameof(BoolValue));
        OnPropertyChanged(nameof(X));
        OnPropertyChanged(nameof(Y));
        OnPropertyChanged(nameof(Z));
        OnPropertyChanged(nameof(W));
        OnPropertyChanged(nameof(ColorValue));
        OnPropertyChanged(nameof(ColorComponents));
        OnPropertyChanged(nameof(Status));
        OnPropertyChanged(nameof(InlineDisplayValue));
        RaiseFormula();
    }

    private string Component(int index)
    {
        if (FormulaPartShown(index) is { } formula) return formula;
        if (Value.ValueKind != JsonValueKind.Array || index >= Value.GetArrayLength()) return string.Empty;
        return NumberText.Show(Value[index].GetDouble(), CultureInfo.CurrentCulture);
    }

    private void SetComponent(int index, string? text)
    {
        if (TakePartFormula(index, text)) return;
        var values = Value.EnumerateArray().Select(item => item.GetDouble()).ToArray();
        if (!NumberText.Read(text, index < values.Length ? values[index] : 0, CultureInfo.CurrentCulture, out var number))
        {
            Reject("Messages.EnterValidNumber");
            return;
        }
        if (index >= values.Length) return;
        if (IsFormula) SetPart(index, new(null, number));
        else
        {
            values[index] = number;
            SetValue(JsonSerializer.SerializeToElement(values));
        }
    }

    // #115: the points change with the setting, and a big file takes a while.
    private async Task SetPointFileSettingAsync(JsonElement value)
    {
        try { await _graph.SetPointFileSettingAsync(_node, Id, value); }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidOperationException or InvalidDataException)
        {
            if (!_disposed) Reject(MessageLocalization.Error(exception.Message));
        }
    }

    private bool SetValue(JsonElement value)
    {
        if (_disposed) return false;
        if ((_hasInspectorTargetGuard || _exposed is not null) && !IsCurrentInspectorTarget()) return false;
        if (HasConnection || IsEffectiveLocked) return false;
        try
        {
            if (_exposed is { } item)
                _graph.SetGroupInstanceValue(_node, new(item.Id, [new(value.Clone())]));
            else if (_graph.IsPointFileSetting(_node, Id)) _ = SetPointFileSettingAsync(value);
            else _graph.SetParameter(_node, Id, value);
            Status = string.Empty;
            Refresh();
            return true;
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
        {
            Reject(MessageLocalization.Error(ex.Message));
            return false;
        }
    }

    private void Reject(string message)
    {
        if (_disposed) return;
        Status = message;
        Refresh();
    }

    internal void ClearStatus() => Status = string.Empty;

    private void OnGraphConnectionsChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (_disposed) return;
        if (e.Action == NotifyCollectionChangedAction.Reset)
        {
            // Another level opens. The parameters of the one that is left keep what they show, and a level that comes back has the
            // same connections as before (#364).
            if (!_graph.IsLeavingLevel && _graph.IsOpen(_node) &&
                (!ReferenceEquals(_shownConnection, InputConnection) || _shownReadOnly != _graph.IsReadOnly))
            {
                Refresh();
                _node.RefreshWidth(); // a field that comes or goes
            }
        }
        else if ((e.OldItems?.OfType<GraphConnectionViewModel>().Any(connection => connection.Target == _node) ?? false) ||
            (e.NewItems?.OfType<GraphConnectionViewModel>().Any(connection => connection.Target == _node) ?? false))
        {
            Refresh();
        }
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        if (_exposed is null) _graph.Connections.CollectionChanged -= OnGraphConnectionsChanged;
        DetachEngineAssets();
        ClearStatus();
        DetachFormula();
    }
}
