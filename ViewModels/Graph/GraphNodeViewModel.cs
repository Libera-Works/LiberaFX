using Avalonia;
using Avalonia.Media;
using System.Globalization;
using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed record GraphInputPortItem(GraphInputPortDefinition Port, NodeParameterEditorViewModel? Parameter);

public sealed class GraphNodeViewModel : ObservableObject
{
    public const double NodeWidth = 240;
    public const double PortCenterOffset = 53;
    public const double PortHorizontalOffset = 19;

    private readonly GraphWorkspaceViewModel _workspace;
    private readonly GraphNodeDefinition _baseDefinition;
    private GraphNodeDefinition _definition;
    private string _name;
    private double _x;
    private double _y;
    private double? _previewX;
    private double? _previewY;
    private double? _previewWidth;
    private double? _previewHeight;
    private bool? _previewExpanded;
    private bool _isSelected;
    private bool _isDetailsExpanded;
    private bool _isAdvancedExpanded;
    private FCurveSnapshot? _curve;
    private IReadOnlyList<SignalTimelineKey>? _signalKeys;
    private IReadOnlyList<NodeParameterSnapshot>? _parameters;
    private string _diagnosticText = string.Empty;
    private readonly Dictionary<NodeParameterEditorViewModel, string> _advancedEditorErrors = [];

    public Guid Id { get; }

    internal GraphWorkspaceViewModel Workspace => _workspace;

    public GraphNodeDefinition Definition => _definition;
    internal GraphNodeDefinition BaseDefinition => _baseDefinition;
    public bool IsPolymorphic { get; }

    public FCurveSnapshot? Curve => _curve;
    public IReadOnlyList<SignalTimelineKey>? SignalKeys => _signalKeys;
    public IReadOnlyList<NodeParameterSnapshot>? Parameters => _parameters;
    public GraphSnapshot? ChildGraph { get; private set; }
    public IReadOnlyList<GroupInstanceValue>? GroupOverrides { get; private set; }
    public GroupAssetReference? GroupAsset { get; private set; }
    public bool IsGraphGroup => ChildGraph is not null;
    public bool IsSpawnableGroup => Definition.Kind == GraphNodeKind.SpawnableGroup;
    public bool IsSequence => SequenceSchema.IsSequence(Definition.Kind);
    public bool IsPreviewDebugDraw => Definition.Kind.Value is "DebugText" or "DebugModel";
    public bool IsCpuSpriteDraw => Definition.IsCpuRenderer || Definition.TypeName == "CpuParticleSpriteDraw";
    public string CpuSpriteDrawSummary
    {
        get
        {
            if (!IsCpuSpriteDraw) return string.Empty;
            var hasMaterial = _workspace.Connections.Any(c => c.Target == this && c.TargetPortId == "material");
            var isSpriteAnim = Definition.TypeName == "CpuParticleSpriteAnimationDraw" ||
                Parameters?.FirstOrDefault(p => p.Id == "spriteAnimationEnabled")?.Value.ValueKind == JsonValueKind.True;
            var texSrc = Parameters?.FirstOrDefault(p => p.Id == "textureSource")?.Value;
            var srcLabel = hasMaterial ? "Material Pin" :
                isSpriteAnim ? "Sprite Animation" :
                texSrc is { ValueKind: JsonValueKind.Number } n && n.TryGetInt32(out var mode)
                    ? mode switch { 1 => "Builtin: White", 2 => "Builtin: Radial Glow", _ => "Texture" }
                    : Definition.Name;
            var blend = Parameters?.FirstOrDefault(p => p.Id == "blendMode")?.Value.GetString() ?? "Alpha";
            var flip = Parameters?.FirstOrDefault(p => p.Id == "flipbookEnabled")?.Value.ValueKind == JsonValueKind.True;
            if (!flip) return $"{srcLabel} • {blend}";
            var cols = Parameters?.FirstOrDefault(p => p.Id == "atlasColumns")?.Value.GetInt32() ?? 1;
            var rows = Parameters?.FirstOrDefault(p => p.Id == "atlasRows")?.Value.GetInt32() ?? 1;
            return $"{srcLabel} • {blend} • Flipbook {cols}x{rows}";
        }
    }
    public bool IsVisibilityToggleable => PreviewVisibilityFilter.IsToggleable(Definition.Kind);
    public bool IsPreviewMuted
    {
        get => _workspace.PreviewVisibility?.IsMuted(Id) == true;
        set
        {
            if (IsPreviewMuted != value) _workspace.PreviewVisibility?.ToggleMute(Id);
            OnPropertyChanged();
        }
    }
    public bool IsPreviewSolo
    {
        get => _workspace.PreviewVisibility?.IsSolo(Id) == true;
        set
        {
            if (IsPreviewSolo != value) _workspace.PreviewVisibility?.ToggleSolo(Id);
            OnPropertyChanged();
        }
    }
    public string PreviewDebugDrawStatus => !IsPreviewDebugDraw ? string.Empty :
        LocalizationService.Shared.Get(Parameters?.FirstOrDefault(item => item.Id == "enabled")?.Value.GetBoolean() == false
            ? "DebugDraw.Disabled" : "DebugDraw.Active");
    public bool IsFieldCollect => BaseDefinition.Kind.Value == "WorldFieldCollectParticles";
    public string FieldReadbackSummary => IsFieldCollect ? _workspace.FieldReadbackSummary(this) : string.Empty;
    public bool IsPreviewSignal => SignalTimeline.Supports(BaseDefinition.Kind);
    public bool CanSendPreviewSignal => _workspace.CanSendPreviewSignal(this);
    public string PreviewSignalSendHelp => LocalizationService.Shared.Get(CanSendPreviewSignal
        ? "Editor.SignalSend.Help" : "Editor.SignalSend.InstanceTargetRequired");
    public bool CanAddSequenceOutput => IsSequence && OutputPorts.Count < SequenceSchema.MaximumOutputs;
    public bool CanRemoveSequenceOutput => IsSequence && OutputPorts.Count > 1;
    private DynamicPinGroupDefinition? DynamicInputGroup => BaseDefinition.DynamicPins?.FirstOrDefault(group => !group.IsOutput);
    private DynamicPinGroupDefinition? DynamicOutputGroup => BaseDefinition.DynamicPins?.FirstOrDefault(group => group.IsOutput);
    public bool HasDynamicInputs => DynamicInputGroup is not null;
    public bool HasDynamicOutputs => IsSequence || DynamicOutputGroup is not null;
    public bool HasDynamicPins => HasDynamicInputs || HasDynamicOutputs;
    public bool CanAddDynamicInput => DynamicInputGroup is { } group &&
        (group.MaxCount is not { } max || DynamicPinSchema.Count(group, Parameters) < max);
    public bool CanRemoveDynamicInput => DynamicInputGroup is { } group && DynamicPinSchema.Count(group, Parameters) > group.MinCount;
    public bool CanAddDynamicOutput => IsSequence ? CanAddSequenceOutput :
        DynamicOutputGroup is { } group && (group.MaxCount is not { } max || DynamicPinSchema.Count(group, Parameters) < max);
    public bool CanRemoveDynamicOutput => IsSequence ? CanRemoveSequenceOutput :
        DynamicOutputGroup is { } group && DynamicPinSchema.Count(group, Parameters) > group.MinCount;
    public bool IsLifecycleNode => IsSpawnableGroup ||
        Definition.Kind.Value is "LifeTime" or "Delay";
    public string LifecycleRoleLabel => !IsLifecycleNode ? string.Empty :
        LocalizationService.Shared.Get(IsSpawnableGroup ? "Editor.Lifecycle.OwnerRole" :
            Definition.Kind.Value == "LifeTime" ? "Editor.Lifecycle.InstanceLifeRole" : "Editor.Lifecycle.DelayRole");
    public string LifecycleSummary => !IsLifecycleNode ? string.Empty :
        IsSpawnableGroup ? SpawnableLifeTimeSummary() :
        Definition.Kind.Value == "LifeTime" ? ParameterSecondsSummary("LifeTime") : ParameterSecondsSummary("Delay");
    public string LifecycleSummaryHelp => !IsLifecycleNode ? string.Empty :
        LocalizationService.Shared.Get(IsSpawnableGroup ? "Editor.Lifecycle.OwnerHelp" :
            Definition.Kind.Value == "LifeTime" ? "Editor.Lifecycle.InstanceLifeHelp" : "Editor.Lifecycle.DelayHelp");
    public IBrush LifecycleAccentBrush => ThemeSettingsService.EditorBrush(
        IsSpawnableGroup || Definition.Kind.Value == "LifeTime" ? "GraphParameter" : "GraphSignal");
    public bool ShowGroupHint => IsGraphGroup && !IsSpawnableGroup;
    public bool IsGpuParticle => GpuParticleEditorService.IsGpu(Definition.Kind);
    public bool IsProcedural => ProceduralResourceSchema.IsMetadata(Definition.Kind);
    public bool HasInlineWorkspace => IsGraphGroup || IsGpuParticle || IsProcedural;
    public bool ShowCollapsedResizeGrip => HasInlineWorkspace && !IsInlineExpanded;
    public bool IsComment => Definition.Kind == GraphNodeKind.Comment;
    public bool IsReroute => BaseDefinition.Kind.Value == "Reroute";
    public bool IsNamedRerouteDeclaration => BaseDefinition.Kind.Value == "NamedRerouteDeclaration";
    public bool IsNamedRerouteUsage => BaseDefinition.Kind.Value == "NamedRerouteUsage";
    public bool IsNamedReroute => IsNamedRerouteDeclaration || IsNamedRerouteUsage;
    public bool IsAnyReroute => IsReroute || IsNamedReroute;
    public bool ShowStandardNodeBody => !IsComment && !IsReroute;
    public GraphInputPortDefinition? RerouteInputPort => IsReroute ? InputPorts.FirstOrDefault() : null;
    public GraphOutputPortDefinition? RerouteOutputPort => IsReroute ? OutputPorts.FirstOrDefault() : null;
    public bool HasPorts => !IsComment && (!IsGraphGroup ||
        IsSpawnableGroup || Definition.InputPorts is { Count: > 0 } || Definition.OutputPorts is { Count: > 0 });
    public bool ShowPortType => HasPorts && !IsAnyReroute && Definition.Kind != GraphNodeKind.GraphGroup;
    public string OriginalNodeName => LocalizationService.Shared.GetNodeLabel(BaseDefinition.DisplayNameKey, BaseDefinition.Name);
    public int InputColumnSpan => Definition.OutputPorts is not null && OutputPorts.Count == 0 ? 3 : 1;
    // These are authored sources. Keep old relay connections readable in saved projects,
    // but do not offer an input connector on new constant/event nodes.
    public bool HasLegacyInput => HasPorts && Definition.InputPorts is null &&
        BaseDefinition.Kind.Value is not ("Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Int32" or "Bool" or "Signal" or "OwnerMatrix");
    public bool HasVisibleLegacyInput => HasLegacyInput && (IsAdvancedExpanded ||
        !Definition.IsAdvancedInput(null) || _workspace.Connections.Any(c => c.Target == this && c.TargetPortId is null));
    public bool HasCustomInputs => HasPorts && Definition.InputPorts is { Count: > 0 };
    public bool IsCpuParticleAttributeStage =>
        BaseDefinition.Kind.Value is "CpuParticleAttributesInput" or "CpuParticleAttributesOutput" or "CpuParticleReadById";
    public bool ShowInlineDynamicInputs => HasDynamicInputs && !IsCpuParticleAttributeStage;
    public bool ShowInlineDynamicOutputs => HasDynamicOutputs && !IsCpuParticleAttributeStage;

    public sealed class CpuCustomPinNameEntry(GraphNodeViewModel node, string portId, string defaultName)
    {
        private readonly string _portId = portId;
        public string PortId => _portId;
        public string DefaultName { get; } = defaultName;
        public string Name
        {
            get => node.GetCpuCustomPinName(_portId) ?? string.Empty;
            set => node.SetCpuCustomPinName(_portId, value);
        }
    }

    private Dictionary<string, string> ReadCpuCustomPinNames()
    {
        var raw = Parameters?.FirstOrDefault(p => p.Id == "customNames")?.Value;
        if (raw is { ValueKind: JsonValueKind.String } el && el.GetString() is { Length: > 0 } json)
        {
            try
            {
                return JsonSerializer.Deserialize<Dictionary<string, string>>(json) ?? [];
            }
            catch (JsonException) { }
        }
        return [];
    }

    public string? GetCpuCustomPinName(string portId) =>
        ReadCpuCustomPinNames().TryGetValue(portId, out var custom) && !string.IsNullOrWhiteSpace(custom)
            ? custom
            : null;

    public void SetCpuCustomPinName(string portId, string? name)
    {
        var map = ReadCpuCustomPinNames();
        var trimmed = name?.Trim() ?? string.Empty;
        if (string.IsNullOrEmpty(trimmed)) map.Remove(portId);
        else map[portId] = trimmed;
        _workspace.SetParameter(this, "customNames", JsonSerializer.SerializeToElement(JsonSerializer.Serialize(map)));
        OnPropertyChanged(nameof(InputPorts));
        OnPropertyChanged(nameof(VisibleInputPortItems));
        OnPropertyChanged(nameof(OutputPorts));
        OnPropertyChanged(nameof(CpuCustomPinNames));
        RefreshAdvancedPresentation();
    }

    public IReadOnlyList<CpuCustomPinNameEntry> CpuCustomPinNames
    {
        get
        {
            if (!IsCpuParticleAttributeStage) return [];
            var group = DynamicInputGroup ?? DynamicOutputGroup;
            if (group is null) return [];
            var count = DynamicPinSchema.Count(group, Parameters);
            return Enumerable.Range(0, count)
                .Select(i => new CpuCustomPinNameEntry(this, DynamicPinSchema.PinId(group, i), DynamicPinSchema.PinName(group, i)))
                .ToArray();
        }
    }

    public IReadOnlyList<GraphInputPortDefinition> InputPorts
    {
        get
        {
            IReadOnlyList<GraphInputPortDefinition> ports = Definition.InputPorts ?? [];
            if (ports.Any(port => port.DisplayNameKey is not null))
                ports = ports.Select(port => port with
                    { Name = LocalizationService.Shared.GetNodeLabel(port.DisplayNameKey, port.Name) }).ToArray();
            if (CpuParticleSchema.SharedRendererRolesAvailable &&
                CpuParticleSchema.IsContainer(BaseDefinition.Kind) && ChildGraph is { } child)
            {
                ports = ports.Select(port =>
                {
                    var boundary = child.Nodes.FirstOrDefault(node =>
                        CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial" &&
                        CpuParticleSchema.PortId(node.Id) == port.Id);
                    var edge = boundary is null ? null : child.Connections.FirstOrDefault(item =>
                        item.SourceNodeId == boundary.Id);
                    var draw = edge is null ? null : child.Nodes.FirstOrDefault(node =>
                        node.Id == edge.TargetNodeId && CpuParticleSchema.IsRenderer(node.Kind));
                    if (draw is null || edge!.TargetPortId != "material") return port;
                    return port with { Name = $"{CpuRendererLabel(child, draw)}: {LocalizationService.Shared.Get("SharedRibbon.Material")}" };
                }).ToArray();
            }
            if (IsCpuParticleAttributeStage && ports.Count > 0)
            {
                var namesMap = ReadCpuCustomPinNames();
                if (namesMap.Count > 0)
                {
                    return ports.Select(port => namesMap.TryGetValue(port.Id, out var custom) && !string.IsNullOrWhiteSpace(custom)
                        ? port with { Name = custom }
                        : port).ToArray();
                }
            }
            if (Definition.Kind.Value == "Transform")
            {
                return ports.Select(port => port.Id == "parent" ? port with
                {
                    Name = LocalizationService.Shared.Get("TransformOrder.Parent"),
                    ToolTip = LocalizationService.Shared.Get("TransformOrder.ParentHelp")
                } : port).ToArray();
            }
            if (IsPreviewDebugDraw) return ports.Select(port => port with { Name = LocalizationService.Shared.Get(
                port.Id == "matrix" ? "DebugDraw.Matrix" : "DebugDraw.Visible") }).ToArray();
            if (!ProceduralResourceSchema.IsMetadata(Definition.Kind)) return ports;
            var model = ProceduralResourceSchema.Name(Definition.Kind) == "ProceduralModel";
            var names = model ? ProceduralResourceSchema.ModifierNames : ProceduralResourceSchema.PixelNames;
            string? LocalizeHeader(string? header)
            {
                if (string.IsNullOrEmpty(header)) return header;
                var label = names.FirstOrDefault(name => header.EndsWith(". " + name, StringComparison.Ordinal));
                return label is null ? header : header[..^label.Length] +
                    LocalizationService.Shared.Get("Procedural." + (model ? "Modifier." : "Pixel.") + label);
            }
            return ports.Select(port =>
            {
                if (!ProceduralResourceSchema.TryParseScalarPort(port.Id, out _, out _)) return port;
                var localizedName = LocalizationService.Shared.GetOrDefault("Procedural.Parameter." + port.Name, port.Name);
                var localizedHeader = LocalizeHeader(port.GroupHeader);
                return port with { Name = localizedName, GroupHeader = localizedHeader };
            }).ToArray();
        }
    }
    public bool HasLegacyOutput => HasPorts && Definition.OutputPorts is null;
    public bool HasCustomOutputs => HasPorts && Definition.OutputPorts is not null && OutputPorts.Count > 0;
    public int OutputColumn => HasVisibleLegacyInput || VisibleInputPorts.Count > 0 ? 2 : 0;
    public int OutputColumnSpan => HasVisibleLegacyInput || VisibleInputPorts.Count > 0 ? 1 : 3;
    public IReadOnlyList<GraphOutputPortDefinition> OutputPorts
    {
        get
        {
            var ports = Definition.OutputPorts ?? [];
            if (CpuParticleSchema.IsContainer(BaseDefinition.Kind) && ChildGraph is { } child)
            {
                var draws = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
                return ports.Where(port =>
                    !port.Id.StartsWith(CpuParticleSchema.RendererReferencePrefix, StringComparison.Ordinal) ||
                    _workspace.Connections.Any(edge => edge.Source == this && edge.SourcePortId == port.Id))
                    .Select(port =>
                {
                    if (!port.Id.StartsWith(CpuParticleSchema.RendererReferencePrefix, StringComparison.Ordinal))
                        return port.DisplayNameKey is null ? port : port with
                            { Name = LocalizationService.Shared.GetNodeLabel(port.DisplayNameKey, port.Name) };
                    var index = Array.FindIndex(draws, node => CpuParticleSchema.RendererPortId(node.Id) == port.Id);
                    if (index < 0) return port;
                    return port with { Name = CpuRendererLabel(child, draws[index]) };
                }).ToArray();
            }

            if (BaseDefinition.Kind.Value is "EffectAge" or "InstanceAge")
                return ports.Select(port => port with { Name = LocalizationService.Shared.Get(
                    port.Id == "real" ? "Editor.Time.Real" : "Editor.Time.Scaled") }).ToArray();
            if (IsCpuParticleAttributeStage && ports.Count > 0)
            {
                var namesMap = ReadCpuCustomPinNames();
                if (namesMap.Count > 0)
                {
                    return ports.Select(port => namesMap.TryGetValue(port.Id, out var custom) && !string.IsNullOrWhiteSpace(custom)
                        ? port with { Name = custom }
                        : port).ToArray();
                }
            }

            return ports.Any(port => port.DisplayNameKey is not null)
                ? ports.Select(port => port with
                    { Name = LocalizationService.Shared.GetNodeLabel(port.DisplayNameKey, port.Name) }).ToArray()
                : ports;
        }
    }
    private static string CpuRendererLabel(GraphSnapshot child, GraphNodeSnapshot draw)
    {
        var draws = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
        var index = Array.FindIndex(draws, node => node.Id == draw.Id);
        var definition = GraphNodeDefinition.Find(draw.Kind);
        var typeName = definition is null ? draw.Name :
            LocalizationService.Shared.GetNodeLabel(definition.DisplayNameKey, definition.Name);
        var name = definition is not null && !string.IsNullOrWhiteSpace(draw.Name) && draw.Name != definition.Name
            ? LocalizationService.Shared.Get("SharedRibbon.NamedRenderer", draw.Name, typeName) : typeName;
        return draws.Length > 1 && index >= 0 ? $"{name} #{index + 1}" : name;
    }

    public double OutputPortOffset(string? portId)
    {
        var ports = VisibleOutputPorts;
        for (var index = 0; index < ports.Count; index++)
            if (ports[index].Id == portId) return 5 + index * 24;
        return 0;
    }
    internal const double MaxCommentSize = 1_000_000;
    public double CommentWidth => _previewWidth ?? CommentNumber("width", 360, 180, MaxCommentSize);
    public double CommentHeight => _previewHeight ?? CommentNumber("height", 200, 80, MaxCommentSize);
    internal const string InlineExpandedId = "editor.inline.expanded";
    internal const string InlineWidthId = "editor.inline.width";
    internal const string InlineHeightId = "editor.inline.height";
    internal const string NodeLockedId = "editor.locked";
    internal const string ParameterLockedPrefix = "editor.locked.";
    internal static string ParameterLockId(string parameterId) => ParameterLockedPrefix + parameterId;
    public bool IsLocked => Parameters?.FirstOrDefault(p =>
        p.Id == NodeLockedId && p.Type == "bool")?.Value.ValueKind == JsonValueKind.True;
    public bool IsParameterLocked(string parameterId) => Parameters?.FirstOrDefault(p =>
        p.Id == ParameterLockId(parameterId) && p.Type == "bool")?.Value.ValueKind == JsonValueKind.True;
    public bool IsInlineExpanded => HasInlineWorkspace && (_previewExpanded ?? (Parameters?.FirstOrDefault(p =>
        p.Id == InlineExpandedId && p.Type == "bool")?.Value.ValueKind == JsonValueKind.True));
    public double InlineWidth => _previewWidth ?? InlineNumber(InlineWidthId, 640, 280, 2400);
    public double InlineHeight => _previewHeight ?? InlineNumber(InlineHeightId, 380, 160, 1600);
    public double RenderedWidth => IsComment ? CommentWidth : IsReroute ? 24 : IsInlineExpanded ? InlineWidth : CalculatedNodeWidth;

    private double CalculatedNodeWidth
    {
        get
        {
            var maxInput = HasCustomInputs
                ? VisibleInputPorts.Select(p => p.Name.Length).DefaultIfEmpty(0).Max()
                : (HasVisibleLegacyInput ? 6 : 0);
            var maxOutput = HasCustomOutputs
                ? VisibleOutputPorts.Select(p => p.Name.Length).DefaultIfEmpty(0).Max()
                : (HasLegacyOutput ? 6 : 0);
            var left = maxInput > 0 ? maxInput * 7.5 + 32 : 0;
            var right = maxOutput > 0 ? maxOutput * 7.5 + 32 : 0;
            var needed = (left > 0 && right > 0)
                ? Math.Max(left, right) * 2 + 28
                : left + right + 28;
            var minWidth = !HasConstantEditor && VisibleInputPortItems.Any(item => item.Parameter is not null)
                ? 280.0
                : NodeWidth;
            return Math.Clamp(Math.Ceiling(needed), minWidth, 520);
        }
    }

    private double InlineNumber(string id, double fallback, double min, double max)
    {
        var parameter = Parameters?.FirstOrDefault(p => p.Id == id && p.Type == "float");
        return parameter?.Value.ValueKind == JsonValueKind.Number &&
            parameter.Value.TryGetDouble(out var number) && double.IsFinite(number)
            ? Math.Clamp(number, min, max) : fallback;
    }

    internal void SetChildGraphValue(GraphSnapshot? graph)
    {
        if (ReferenceEquals(ChildGraph, graph)) return;
        ChildGraph = graph;
        RefreshEffectiveDefinition();
        OnPropertyChanged(nameof(ChildGraph));
        OnPropertyChanged(nameof(ShowGroupHint));
        OnPropertyChanged(nameof(HasPorts));
        RefreshLifecyclePresentation();
    }

    internal void PreviewInlineSize(double width, double height, bool? expanded = null)
    {
        _previewExpanded = expanded;
        _previewWidth = Math.Clamp(width, 280, 2400);
        _previewHeight = Math.Clamp(height, 160, 1600);
        RefreshInlinePresentation();
    }

    internal void CancelInlineSize()
    {
        _previewExpanded = null;
        _previewWidth = null;
        _previewHeight = null;
        RefreshInlinePresentation();
    }

    private void RefreshInlinePresentation()
    {
        OnPropertyChanged(nameof(IsInlineExpanded));
        OnPropertyChanged(nameof(ShowCollapsedResizeGrip));
        OnPropertyChanged(nameof(InlineWidth));
        OnPropertyChanged(nameof(InlineHeight));
        OnPropertyChanged(nameof(RenderedWidth));
    }
    public string CommentText
    {
        get => IsComment && Definition.Parameters.FirstOrDefault(item => item.Id == "text") is { } definition
            ? GetParameterValue(definition).GetString() ?? "" : "";
        set { if (IsComment) _workspace.SetParameter(this, "text", JsonSerializer.SerializeToElement(value ?? "")); }
    }
    public CommentFormat CommentStyle => IsComment && Definition.Parameters.FirstOrDefault(item => item.Id == "format") is { } format
        && GetParameterValue(format).TryGetInt32(out var value) && Enum.IsDefined((CommentFormat)value)
        ? (CommentFormat)value : CommentFormat.Text;
    public bool HasFormattedComment => IsComment && CommentStyle != CommentFormat.Text;
    public bool HasParameters => InlineParameters.Count > 0;
    public bool HasConstantEditor => BaseDefinition.Kind.Value is
        "Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Int32" or "Bool";
    public bool HasExpandableParameters => HasParameters && !HasConstantEditor;
    public IReadOnlyList<NodeParameterEditorViewModel> InlineParameters { get; private set; }
    public IReadOnlyList<NodeParameterEditorViewModel> VisibleInlineParameters =>
        InlineParameters.Where(parameter => !parameter.IsAdvanced || IsAdvancedExpanded || parameter.HasConnection).ToArray();
    public IReadOnlyList<NodeParameterEditorViewModel> ConnectedAdvancedInlineParameters =>
        InlineParameters.Where(parameter => parameter.IsAdvanced && parameter.HasConnection).ToArray();
    public bool ShowConnectedAdvancedInlineParameters =>
        !IsDetailsExpanded && !HasConstantEditor && ConnectedAdvancedInlineParameters.Count > 0;
    internal double RenderedHeight { get; set; } = 80;
    private Dictionary<string, Point> _inputAnchors = [];
    private Dictionary<string, Point> _outputAnchors = [];
    internal Point InputAnchor(string? id) => _inputAnchors.GetValueOrDefault(id ?? "",
        new Point(PortHorizontalOffset, PortCenterOffset + InputPortOffset(id)));
    internal Point OutputAnchor(string? id) => _outputAnchors.GetValueOrDefault(id ?? "",
        new Point(RenderedWidth - PortHorizontalOffset, PortCenterOffset + OutputPortOffset(id)));
    private double InputPortOffset(string? id)
    {
        var ports = VisibleInputPorts;
        for (var index = 0; index < ports.Count; index++)
            if (ports[index].Id == id) return 5 + index * 24;
        return 0;
    }

    internal void SetPortAnchors(Dictionary<string, Point> inputs, Dictionary<string, Point> outputs)
    {
        if (inputs.Count == _inputAnchors.Count && outputs.Count == _outputAnchors.Count &&
            inputs.All(pair => _inputAnchors.TryGetValue(pair.Key, out var point) && point == pair.Value) &&
            outputs.All(pair => _outputAnchors.TryGetValue(pair.Key, out var point) && point == pair.Value)) return;
        _inputAnchors = inputs;
        _outputAnchors = outputs;
        OnPropertyChanged("PortGeometry");
    }

    public bool IsDetailsExpanded
    {
        get => _isDetailsExpanded;
        set
        {
            if (SetProperty(ref _isDetailsExpanded, value))
                OnPropertyChanged(nameof(ShowConnectedAdvancedInlineParameters));
        }
    }

    public bool IsAdvancedExpanded
    {
        get => _isAdvancedExpanded;
        set
        {
            if (SetProperty(ref _isAdvancedExpanded, value)) RefreshAdvancedPresentation();
        }
    }

    public bool HasAdvanced => VisibleParameters(Definition).Any(parameter => parameter.Advanced) ||
        (HasLegacyInput && Definition.IsAdvancedInput(null)) ||
        (Definition.InputPorts?.Any(port => Definition.IsAdvancedInput(port.Id)) ?? false) ||
        OutputPorts.Any(port => port.Advanced);

    public IReadOnlyList<GraphInputPortDefinition> VisibleInputPorts => InputPorts.Where(port =>
        !(port.Hidden && !_workspace.Connections.Any(connection => connection.Target == this && connection.TargetPortId == port.Id)) &&
        !(IsGpuParticle && port.Id == "emitterPosition" &&
          !_workspace.Connections.Any(connection => connection.Target == this && connection.TargetPortId == port.Id)) &&
        (IsAdvancedExpanded || !Definition.IsAdvancedInput(port.Id) ||
         _workspace.Connections.Any(connection => connection.Target == this && connection.TargetPortId == port.Id))).ToArray();

    public IReadOnlyList<GraphInputPortItem> VisibleInputPortItems => VisibleInputPorts
        .Select(port => new GraphInputPortItem(
            port,
            InlineParameters.FirstOrDefault(parameter => parameter.Id == port.Id)))
        .ToArray();

    public IReadOnlyList<GraphOutputPortDefinition> VisibleOutputPorts => OutputPorts.Where(port =>
        IsAdvancedExpanded || !Definition.IsAdvancedOutput(port.Id) ||
        _workspace.Connections.Any(connection => connection.Source == this && connection.SourcePortId == port.Id)).ToArray();

    public string AdvancedSummary
    {
        get
        {
            var changed = VisibleParameters(Definition).Count(parameter => parameter.Advanced &&
                !NodeParameter.ValuesEqual(GetParameterValue(parameter), parameter.DefaultValue));
            var connected = _workspace.Connections.Count(connection =>
                connection.Target == this && Definition.IsAdvancedInput(connection.TargetPortId) ||
                connection.Source == this && Definition.IsAdvancedOutput(connection.SourcePortId));
            var errors = _advancedEditorErrors.Keys.Select(editor => editor.Id).Distinct(StringComparer.Ordinal).Count();
            return LocalizationService.Shared.Get("Panels.AdvancedSummary", changed, connected, errors) +
                (HasDiagnostics ? " " + LocalizationService.Shared.Get("Panels.AdvancedNodeDiagnostic") : "");
        }
    }

    internal void SetAdvancedEditorStatus(NodeParameterEditorViewModel editor, string status)
    {
        if (string.IsNullOrEmpty(status)) _advancedEditorErrors.Remove(editor);
        else _advancedEditorErrors[editor] = status;
        OnPropertyChanged(nameof(AdvancedSummary));
    }

    internal void ClearAdvancedEditorErrors(string id)
    {
        foreach (var editor in _advancedEditorErrors.Keys.Where(editor => editor.Id == id).ToArray())
            editor.ClearStatus();
    }

    internal void RefreshAdvancedPresentation()
    {
        foreach (var parameter in InlineParameters.Where(parameter => parameter.IsAdvanced))
            parameter.Refresh();
        OnPropertyChanged(nameof(HasAdvanced));
        OnPropertyChanged(nameof(HasCustomOutputs));
        OnPropertyChanged(nameof(InputColumnSpan));
        OnPropertyChanged(nameof(VisibleInputPorts));
        OnPropertyChanged(nameof(VisibleInputPortItems));
        OnPropertyChanged(nameof(VisibleOutputPorts));
        OnPropertyChanged(nameof(VisibleInlineParameters));
        OnPropertyChanged(nameof(ConnectedAdvancedInlineParameters));
        OnPropertyChanged(nameof(ShowConnectedAdvancedInlineParameters));
        OnPropertyChanged(nameof(HasVisibleLegacyInput));
        OnPropertyChanged(nameof(OutputColumn));
        OnPropertyChanged(nameof(OutputColumnSpan));
        OnPropertyChanged(nameof(RenderedWidth));
        OnPropertyChanged(nameof(AdvancedSummary));
    }

    public string Name
    {
        get => _name;
        set => _workspace.RenameNode(this, value);
    }

    public string DisplayName
    {
        get
        {
            var text = LocalizationService.Shared;
            if (IsNamedReroute)
            {
                var rerouteName = Parameters?.FirstOrDefault(p => p.Id == "name")?.Value is { ValueKind: JsonValueKind.String } paramValue
                    ? paramValue.GetString()?.Trim()
                    : null;
                if (!string.IsNullOrWhiteSpace(rerouteName))
                {
                    return $"{rerouteName} ▶";
                }
            }
            if (GroupAsset is { } reference &&
                _workspace.GroupAssets is { } catalog &&
                catalog.Metadata(reference.Id) is { } metadata &&
                catalog.Assets.FirstOrDefault(asset => asset.Id == reference.Id) is { } standard &&
                (Name == standard.Name || Name == text.GetEnglishOrDefault(metadata.NameKey, standard.Name)))
            {
                return text.GetNodeLabel(metadata.NameKey, Name);
            }
            if (IsPolymorphic && GraphPolymorphism.TryFamily(BaseDefinition.Kind, out var family))
            {
                var key = family.DisplayNameKey ?? BaseDefinition.DisplayNameKey;
                if (Name == BaseDefinition.Name || Name == text.GetEnglishOrDefault(key, BaseDefinition.Name))
                {
                    return text.GetNodeLabel(key, Name);
                }
            }
            return Name == BaseDefinition.Name ? text.GetNodeLabel(BaseDefinition.DisplayNameKey, Name) : Name;
        }
    }

    public double X => _x;

    public double Y => _y;

    public double DisplayX => _previewX ?? _x;

    public double DisplayY => _previewY ?? _y;

    public bool IsSelected
    {
        get => _isSelected;
        private set
        {
            if (SetProperty(ref _isSelected, value))
            {
                OnPropertyChanged(nameof(BorderBrush));
            }
        }
    }

    public bool HasDiagnostics => _diagnosticText.Length != 0;
    public string DiagnosticText => _diagnosticText;
    public string? DiagnosticToolTip => string.IsNullOrEmpty(_diagnosticText) ? null : _diagnosticText;
    public string Description => LocalizationService.Shared.GetOrDefault(Definition.DescriptionKey, string.Empty);
    public string HeaderHelp => string.Join(Environment.NewLine, new[] { Description, DiagnosticText }
        .Where(text => !string.IsNullOrEmpty(text)));
    public string? HeaderHelpToolTip => string.IsNullOrEmpty(HeaderHelp) ? null : HeaderHelp;
    internal void RefreshLocalizedText()
    {
        OnPropertyChanged(nameof(OriginalNodeName));
        if (CpuParticleSchema.IsContainer(BaseDefinition.Kind) ||
            BaseDefinition.Kind.Value is "EffectAge" or "InstanceAge" ||
            Definition.OutputPorts?.Any(port => port.DisplayNameKey is not null) == true)
        {
            OnPropertyChanged(nameof(OutputPorts));
            OnPropertyChanged(nameof(RenderedWidth));
        }
        OnPropertyChanged(nameof(DisplayName));
        if (CpuParticleSchema.IsContainer(BaseDefinition.Kind) ||
            IsPreviewDebugDraw || Definition.Kind.Value == "Transform" || ProceduralResourceSchema.IsMetadata(Definition.Kind) ||
            Definition.InputPorts?.Any(port => port.DisplayNameKey is not null) == true) OnPropertyChanged(nameof(InputPorts));
        OnPropertyChanged(nameof(Description));
        OnPropertyChanged(nameof(HeaderHelp));
        OnPropertyChanged(nameof(HeaderHelpToolTip));
        OnPropertyChanged(nameof(LifecycleRoleLabel));
        OnPropertyChanged(nameof(LifecycleSummary));
        OnPropertyChanged(nameof(LifecycleSummaryHelp));
        OnPropertyChanged(nameof(PreviewSignalSendHelp));
        OnPropertyChanged(nameof(PreviewDebugDrawStatus));
        OnPropertyChanged(nameof(CpuSpriteDrawSummary));
        OnPropertyChanged(nameof(FieldReadbackSummary));
        RefreshAdvancedPresentation();
    }
    internal void RefreshLifecyclePresentation()
    {
        OnPropertyChanged(nameof(PreviewDebugDrawStatus));
        OnPropertyChanged(nameof(CpuSpriteDrawSummary));
        OnPropertyChanged(nameof(FieldReadbackSummary));
        OnPropertyChanged(nameof(LifecycleSummary));
        OnPropertyChanged(nameof(LifecycleSummaryHelp));
    }
    public IBrush BorderBrush => HasDiagnostics ? Brushes.Red :
        ThemeSettingsService.EditorBrush(IsSelected ? "NodeSelectedBorder" : "NodeBorder");

    internal void SetDiagnostics(string text)
    {
        if (!SetProperty(ref _diagnosticText, text, nameof(DiagnosticText))) return;
        OnPropertyChanged(nameof(HasDiagnostics));
        OnPropertyChanged(nameof(DiagnosticToolTip));
        OnPropertyChanged(nameof(BorderBrush));
        OnPropertyChanged(nameof(HeaderHelp));
        OnPropertyChanged(nameof(HeaderHelpToolTip));
        OnPropertyChanged(nameof(AdvancedSummary));
    }

    public string PortType => Definition.PortType;
    public string DisplayPortType => GraphNodeDefinition.DisplayPortType(PortType);

    public IBrush PortBrush =>
        ThemeSettingsService.EditorBrush(Definition.PortCategory == GraphPortCategory.Signal ? "GraphSignal" : "GraphParameter");

    public IRelayCommand SelectCommand { get; }

    public IRelayCommand SelectInputPortCommand { get; }

    public IRelayCommand SelectOutputPortCommand { get; }
    public IRelayCommand AddSequenceOutputCommand { get; }
    public IRelayCommand RemoveSequenceOutputCommand { get; }
    public IRelayCommand AddDynamicInputCommand { get; }
    public IRelayCommand RemoveDynamicInputCommand { get; }
    public IRelayCommand AddDynamicOutputCommand { get; }
    public IRelayCommand RemoveDynamicOutputCommand { get; }
    public IRelayCommand SendPreviewSignalCommand { get; }

    public GraphNodeViewModel(
        GraphWorkspaceViewModel workspace,
        GraphNodeDefinition definition,
        string name,
        double x,
        double y,
        Guid? id = null,
        FCurveSnapshot? curve = null,
        GraphSnapshot? childGraph = null,
        IReadOnlyList<NodeParameterSnapshot>? parameters = null,
        GroupAssetReference? groupAsset = null,
        bool isPolymorphic = false,
        IReadOnlyList<GroupInstanceValue>? groupOverrides = null,
        IReadOnlyList<SignalTimelineKey>? signalKeys = null)
    {
        _workspace = workspace;
        _baseDefinition = definition;
        IsPolymorphic = isPolymorphic;
        _definition = EffectiveDefinition(definition, parameters, childGraph);
        Id = id ?? Guid.NewGuid();
        _name = name;
        _x = x;
        _y = y;
        _curve = definition.Kind == GraphNodeKind.FloatFCurve ? curve ?? FCurve.CreateDefault() : null;
        _signalKeys = signalKeys;
        ChildGraph = definition.Kind == GraphNodeKind.GraphGroup || definition.Kind == GraphNodeKind.SpawnableGroup ||
            (CpuParticleSchema.HasChild(definition.Kind) || GpuParticleEditorService.IsGpu(definition.Kind))
            ? childGraph ?? (CpuParticleSchema.HasChild(definition.Kind) ? CpuParticleSchema.CreateChild(definition.Kind) :
                definition.Kind == GraphNodeKind.SpawnableGroup ? GraphDefaults.CreateEffect() : new GraphSnapshot([], [])) : null;
        if (ParticleEmission.IsContainer(definition.Kind))
            ChildGraph = ParticleEmission.Migrate(new GraphSnapshot([new GraphNodeSnapshot(Id, definition.Kind, name, x, y, definition.PortType, definition.PortCategory, ChildGraph: ChildGraph, Parameters: parameters)], [])).Nodes[0].ChildGraph;
        if (GpuParticleEditorService.IsGpu(definition.Kind))
            ChildGraph = GpuRenderGraph.Synchronize(ChildGraph, GpuParticleEditorService.ReadState(parameters, Id), Id);
        _definition = EffectiveDefinition(definition, parameters, ChildGraph);
        GroupAsset = ChildGraph is not null ? groupAsset : null;
        GroupOverrides = ChildGraph is not null ? groupOverrides : null;
        if (IsVisibilityToggleable && _workspace.PreviewVisibility is { } visibility)
        {
            visibility.Changed += (_, _) =>
            {
                OnPropertyChanged(nameof(IsPreviewMuted));
                OnPropertyChanged(nameof(IsPreviewSolo));
            };
        }
        _parameters = parameters;
        InlineParameters = VisibleParameters(_definition)
            .Select(parameter => new NodeParameterEditorViewModel(workspace, this, parameter)).ToArray();
        SelectCommand = new RelayCommand(() => _workspace.SelectNode(this));
        SelectInputPortCommand = new RelayCommand(() => _workspace.CompleteConnection(this));
        SelectOutputPortCommand = new RelayCommand(() => _workspace.BeginConnection(this));
        AddSequenceOutputCommand = new RelayCommand(() => _workspace.SetParameter(this,
            SequenceSchema.OutputCountParameter, JsonSerializer.SerializeToElement(OutputPorts.Count + 1)),
            () => CanAddSequenceOutput);
        RemoveSequenceOutputCommand = new RelayCommand(() => _workspace.SetParameter(this,
            SequenceSchema.OutputCountParameter, JsonSerializer.SerializeToElement(OutputPorts.Count - 1)),
            () => CanRemoveSequenceOutput);
        AddDynamicInputCommand = new RelayCommand(() =>
        {
            if (DynamicInputGroup is { } group)
                _workspace.SetParameter(this, group.ParameterId,
                    JsonSerializer.SerializeToElement(DynamicPinSchema.Count(group, Parameters) + 1));
        }, () => CanAddDynamicInput);
        RemoveDynamicInputCommand = new RelayCommand(() =>
        {
            if (DynamicInputGroup is { } group)
                _workspace.SetParameter(this, group.ParameterId,
                    JsonSerializer.SerializeToElement(DynamicPinSchema.Count(group, Parameters) - 1));
        }, () => CanRemoveDynamicInput);
        AddDynamicOutputCommand = new RelayCommand(() =>
        {
            if (IsSequence) AddSequenceOutputCommand.Execute(null);
            else if (DynamicOutputGroup is { } group)
                _workspace.SetParameter(this, group.ParameterId,
                    JsonSerializer.SerializeToElement(DynamicPinSchema.Count(group, Parameters) + 1));
        }, () => CanAddDynamicOutput);
        RemoveDynamicOutputCommand = new RelayCommand(() =>
        {
            if (IsSequence) RemoveSequenceOutputCommand.Execute(null);
            else if (DynamicOutputGroup is { } group)
                _workspace.SetParameter(this, group.ParameterId,
                    JsonSerializer.SerializeToElement(DynamicPinSchema.Count(group, Parameters) - 1));
        }, () => CanRemoveDynamicOutput);
        SendPreviewSignalCommand = new RelayCommand(() => _workspace.RequestPreviewSignal(this),
            () => CanSendPreviewSignal);
    }

    public void PreviewMoveTo(double x, double y)
    {
        SetProperty(ref _previewX, x, nameof(DisplayX));
        SetProperty(ref _previewY, y, nameof(DisplayY));
    }

    public void MoveTo(double x, double y)
    {
        try
        {
            _workspace.MoveNode(this, x, y);
        }
        finally
        {
            ClearPreviewPosition();
        }
    }

    public void CancelPreviewMove()
    {
        ClearPreviewPosition();
    }

    internal void SetNameValue(string value)
    {
        if (SetProperty(ref _name, value, nameof(Name)))
        {
            OnPropertyChanged(nameof(DisplayName));
            _workspace.RefreshTypeDiagnostics();
        }
    }

    internal void SetCurveValue(FCurveSnapshot value)
    {
        SetProperty(ref _curve, value, nameof(Curve));
    }

    internal void SetSignalKeysValue(IReadOnlyList<SignalTimelineKey>? value) =>
        SetProperty(ref _signalKeys, value, nameof(SignalKeys));

    public JsonElement GetParameterValue(NodeParameterDefinition definition) =>
        Parameters?.FirstOrDefault(item => item.Id == definition.Id && item.Type == definition.Type)?.Value
        ?? definition.DefaultValue;

    internal void SetParametersValue(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var oldParameters = _parameters;
        var oldSchema = SchemaValue(_parameters);
        if (SetProperty(ref _parameters, parameters, nameof(Parameters)))
        {
            foreach (var id in _advancedEditorErrors.Keys.Select(editor => editor.Id).Distinct(StringComparer.Ordinal).ToArray())
            {
                var definition = _definition.Parameters.FirstOrDefault(parameter => parameter.Id == id);
                if (definition is null) { ClearAdvancedEditorErrors(id); continue; }
                JsonElement Value(IReadOnlyList<NodeParameterSnapshot>? values) =>
                    values?.FirstOrDefault(item => item.Id == id && item.Type == definition.Type)?.Value ?? definition.DefaultValue;
                if (!NodeParameter.ValuesEqual(Value(oldParameters), Value(parameters)))
                    ClearAdvancedEditorErrors(id);
            }
            if (!SchemaValuesEqual(oldSchema, SchemaValue(_parameters)) || IsAnyReroute)
                RefreshEffectiveDefinition();
            foreach (var parameter in InlineParameters) parameter.Refresh();
            OnPropertyChanged(nameof(DisplayName));
            OnPropertyChanged(nameof(CommentText));
            OnPropertyChanged(nameof(CommentStyle));
            OnPropertyChanged(nameof(HasFormattedComment));
            OnPropertyChanged(nameof(CommentWidth));
            OnPropertyChanged(nameof(CommentHeight));
            OnPropertyChanged(nameof(RenderedWidth));
            OnPropertyChanged(nameof(IsLocked));
            RefreshInlinePresentation();
            RefreshLifecyclePresentation();
            RefreshAdvancedPresentation();
            _workspace.RefreshTypeDiagnostics();
        }
    }

    private (JsonElement? Render, JsonElement? GameIo, int SequenceOutputs, string DynamicPins) SchemaValue(
        IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var schema = _baseDefinition.Parameters.FirstOrDefault(parameter => parameter.Id == "materialSchema");
        JsonElement? render = schema is null ? null :
            parameters?.FirstOrDefault(parameter => parameter.Id == schema.Id && parameter.Type == schema.Type)?.Value
            ?? schema.DefaultValue;
        return (render, GameIoSchema.ValueTypeValue(_baseDefinition, parameters),
            IsSequence ? SequenceSchema.OutputCount(parameters) : 0,
            DynamicPinSchema.SchemaKey(_baseDefinition, parameters));
    }

    private static bool SchemaValuesEqual(
        (JsonElement? Render, JsonElement? GameIo, int SequenceOutputs, string DynamicPins) left,
        (JsonElement? Render, JsonElement? GameIo, int SequenceOutputs, string DynamicPins) right) =>
        JsonValuesEqual(left.Render, right.Render) && JsonValuesEqual(left.GameIo, right.GameIo) &&
        left.SequenceOutputs == right.SequenceOutputs && left.DynamicPins == right.DynamicPins;

    private static bool JsonValuesEqual(JsonElement? left, JsonElement? right) =>
        left is null && right is null ||
        left is { } a && right is { } b && JsonElement.DeepEquals(a, b);

    private void RefreshEffectiveDefinition()
    {
        var effective = EffectiveDefinition(_baseDefinition, _parameters, ChildGraph);
        if (ReferenceEquals(effective, _definition)) return;
        if (!SetProperty(ref _definition, effective, nameof(Definition))) return;
        foreach (var parameter in InlineParameters) parameter.Dispose();
        InlineParameters = VisibleParameters(effective)
            .Select(parameter => new NodeParameterEditorViewModel(_workspace, this, parameter)).ToArray();
        OnPropertyChanged(nameof(InlineParameters));
        OnPropertyChanged(nameof(InputPorts));
        OnPropertyChanged(nameof(VisibleInputPortItems));
        OnPropertyChanged(nameof(HasCustomInputs));
        OnPropertyChanged(nameof(HasLegacyInput));
        OnPropertyChanged(nameof(HasParameters));
        OnPropertyChanged(nameof(OutputPorts));
        OnPropertyChanged(nameof(RenderedWidth));
        OnPropertyChanged(nameof(HasCustomOutputs));
        OnPropertyChanged(nameof(HasLegacyOutput));
        OnPropertyChanged(nameof(CanAddSequenceOutput));
        OnPropertyChanged(nameof(CanRemoveSequenceOutput));
        OnPropertyChanged(nameof(CanAddDynamicInput));
        OnPropertyChanged(nameof(CanRemoveDynamicInput));
        OnPropertyChanged(nameof(CanAddDynamicOutput));
        OnPropertyChanged(nameof(CanRemoveDynamicOutput));
        OnPropertyChanged(nameof(CpuCustomPinNames));
        AddSequenceOutputCommand.NotifyCanExecuteChanged();
        RemoveSequenceOutputCommand.NotifyCanExecuteChanged();
        AddDynamicInputCommand.NotifyCanExecuteChanged();
        RemoveDynamicInputCommand.NotifyCanExecuteChanged();
        AddDynamicOutputCommand.NotifyCanExecuteChanged();
        RemoveDynamicOutputCommand.NotifyCanExecuteChanged();
        RefreshAdvancedPresentation();
    }

    internal void ApplyResolvedDefinition(GraphNodeDefinition definition)
    {
        if (definition == _definition) return;
        if (definition with { InputPorts = null, OutputPorts = null } == _definition with { InputPorts = null, OutputPorts = null } &&
            (definition.InputPorts is null && _definition.InputPorts is null ||
             definition.InputPorts is not null && _definition.InputPorts is not null && definition.InputPorts.SequenceEqual(_definition.InputPorts)) &&
            (definition.OutputPorts is null && _definition.OutputPorts is null ||
             definition.OutputPorts is not null && _definition.OutputPorts is not null && definition.OutputPorts.SequenceEqual(_definition.OutputPorts))) return;
        _definition = definition;
        OnPropertyChanged(nameof(Definition));
        OnPropertyChanged(nameof(PortBrush));
        OnPropertyChanged(nameof(PortType));
        OnPropertyChanged(nameof(DisplayPortType));
        OnPropertyChanged(nameof(InputPorts));
        OnPropertyChanged(nameof(VisibleInputPortItems));
        OnPropertyChanged(nameof(OutputPorts));
        OnPropertyChanged(nameof(RenderedWidth));
        OnPropertyChanged(nameof(HasCustomInputs));
        OnPropertyChanged(nameof(HasCustomOutputs));
        OnPropertyChanged(nameof(HasLegacyInput));
        OnPropertyChanged(nameof(HasLegacyOutput));
        RefreshLocalizedText();
    }

    internal static GraphNodeDefinition EffectiveDefinition(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? parameters, GraphSnapshot? childGraph) =>
        GroupBoundarySchema.Effective(SpawnableGroupSchema.Effective(
            DynamicPinSchema.Effective(SequenceSchema.Effective(GameIoSchema.Effective(
                RenderNodeSchema.Effective(definition, parameters), parameters), parameters), parameters),
            childGraph), childGraph);

    private IReadOnlyList<NodeParameterDefinition> VisibleParameters(GraphNodeDefinition definition) =>
        definition.Parameters.Where(parameter =>
            !parameter.Hidden &&
            (!IsGpuParticle || parameter.Type != "gpuState") &&
            (!IsSequence || parameter.Id != SequenceSchema.OutputCountParameter) &&
            (!IsComment || parameter.Id != "image") &&
            (!RenderNodeSchema.IsRenderNode(definition) ||
                 parameter.Id is not ("materialSchema" or "spriteData" or "compositionData") &&
                 !parameter.Id.StartsWith("material_", StringComparison.Ordinal))).ToArray();

    internal void SetGroupAssetValue(GroupAssetReference? value)
    {
        GroupAsset = value;
        OnPropertyChanged(nameof(GroupAsset));
        OnPropertyChanged(nameof(DisplayName));
    }

    internal void SetGroupOverridesValue(IReadOnlyList<GroupInstanceValue>? value)
    {
        GroupOverrides = value;
        OnPropertyChanged(nameof(GroupOverrides));
        RefreshLifecyclePresentation();
    }

    internal void PreviewCommentSize(double width, double height)
    {
        SetProperty(ref _previewWidth, Math.Clamp(width, 180, MaxCommentSize), nameof(CommentWidth));
        SetProperty(ref _previewHeight, Math.Clamp(height, 80, MaxCommentSize), nameof(CommentHeight));
        OnPropertyChanged(nameof(RenderedWidth));
    }

    internal void CancelCommentSize()
    {
        _previewWidth = null;
        _previewHeight = null;
        OnPropertyChanged(nameof(CommentWidth));
        OnPropertyChanged(nameof(CommentHeight));
        OnPropertyChanged(nameof(RenderedWidth));
    }

    private double CommentNumber(string id, double fallback, double min, double max)
    {
        if (!IsComment) return fallback;
        var definition = Definition.Parameters.FirstOrDefault(item => item.Id == id);
        return definition is null ? fallback : Math.Clamp(GetParameterValue(definition).GetDouble(), min, max);
    }

    private string ParameterSecondsSummary(string label)
    {
        if (IsSecondsInputDriven(null, Id)) return SecondsState(label, "Editor.Lifecycle.InputDependent");
        return TryGetSeconds(Definition, Parameters, out var seconds)
            ? SecondsSummary(label, SecondsText(seconds))
            : SecondsState(label, "Editor.Lifecycle.Invalid");
    }

    private string SpawnableLifeTimeSummary()
    {
        if (ChildGraph is not { } child)
            return SecondsState("LifeTime", "Editor.Lifecycle.Invalid");
        var lifetimeNodes = child.Nodes.Where(node => node.Kind.Value == "LifeTime").ToArray();
        if (lifetimeNodes.Length == 0)
            return SecondsState("LifeTime", "Editor.Lifecycle.Unbounded");
        if (lifetimeNodes.Length != 1)
            return SecondsState("LifeTime", "Editor.Lifecycle.Invalid");

        var lifetime = lifetimeNodes[0];
        if (IsSecondsInputDriven(child, lifetime.Id))
            return SecondsState("LifeTime", "Editor.Lifecycle.InputDependent");

        var definition = GraphNodeDefinition.All.FirstOrDefault(item => item.Kind == lifetime.Kind);
        if (definition is null || !TryGetSeconds(definition, lifetime.Parameters, out var seconds, out var value))
            return SecondsState("LifeTime", "Editor.Lifecycle.Invalid");

        var exposed = child.ExposedItems?.FirstOrDefault(item => item.Editor == "parameter" &&
            item.Targets.Any(target => target.NodeId == lifetime.Id && target.ParameterId == "seconds"));
        if (exposed is not null && GroupOverrides?.FirstOrDefault(item => item.ItemId == exposed.Id) is { } instanceValue)
        {
            var componentIndex = exposed.Targets.ToList().FindIndex(target =>
                target.NodeId == lifetime.Id && target.ParameterId == "seconds");
            if (componentIndex < 0 || componentIndex >= instanceValue.Components.Count ||
                instanceValue.Components[componentIndex].Value is not { } overrideValue ||
                !TryReadSeconds(overrideValue, out seconds))
                return SecondsState("LifeTime", "Editor.Lifecycle.Invalid");
            value = overrideValue;
            return SecondsSummary("LifeTime",
                LocalizationService.Shared.Get("Editor.Lifecycle.InstanceOverride", FormatSeconds(value)));
        }

        return SecondsSummary("LifeTime", FormatSeconds(value));
    }

    private bool IsSecondsInputDriven(GraphSnapshot? childGraph, Guid nodeId)
    {
        return childGraph is not null
            ? childGraph.Connections.Any(connection => connection.TargetNodeId == nodeId &&
                (connection.TargetPortId is null or "seconds"))
            : _workspace.Connections.Any(connection => connection.Target.Id == nodeId &&
                (connection.TargetPortId is null or "seconds"));
    }

    private static bool TryGetSeconds(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? parameters, out double seconds) =>
        TryGetSeconds(definition, parameters, out seconds, out _);

    private static bool TryGetSeconds(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? parameters, out double seconds, out JsonElement value)
    {
        var parameter = definition.Parameters.FirstOrDefault(item => item.Id == "seconds" && item.Type == "float");
        value = parameter is null ? default :
            parameters?.FirstOrDefault(item => item.Id == parameter.Id && item.Type == parameter.Type)?.Value
            ?? parameter.DefaultValue;
        if (parameter is null || !TryReadSeconds(value, out seconds))
        {
            seconds = 0;
            return false;
        }
        return true;
    }

    private static bool TryReadSeconds(JsonElement value, out double seconds)
    {
        seconds = 0;
        return NodeParameter.IsValidValue("float", value) &&
            (seconds = value.GetDouble()) >= 0;
    }

    private static string FormatSeconds(JsonElement value) =>
        LocalizationService.Shared.Get("Editor.Lifecycle.Seconds",
            value.GetDouble().ToString("G", CultureInfo.CurrentCulture));

    private static string SecondsText(double seconds) =>
        LocalizationService.Shared.Get("Editor.Lifecycle.Seconds",
            seconds.ToString("G", CultureInfo.CurrentCulture));

    private static string SecondsSummary(string label, string value) =>
        LocalizationService.Shared.Get(label == "Delay"
            ? "Editor.Lifecycle.DelaySummary" : "Editor.Lifecycle.LifeTimeSummary", value);

    private static string SecondsState(string label, string key) =>
        SecondsSummary(label, LocalizationService.Shared.Get(key));

    internal void SetPosition(double x, double y)
    {
        if (SetProperty(ref _x, x, nameof(X)))
        {
            OnPropertyChanged(nameof(DisplayX));
        }

        if (SetProperty(ref _y, y, nameof(Y)))
        {
            OnPropertyChanged(nameof(DisplayY));
        }
    }

    internal void SetSelected(bool value)
    {
        IsSelected = value;
    }

    private void ClearPreviewPosition()
    {
        if (_previewX is not null)
        {
            _previewX = null;
            OnPropertyChanged(nameof(DisplayX));
        }

        if (_previewY is not null)
        {
            _previewY = null;
            OnPropertyChanged(nameof(DisplayY));
        }
    }
}
