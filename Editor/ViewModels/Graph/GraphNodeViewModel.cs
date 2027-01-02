using Avalonia;
using Avalonia.Media;
using System.Globalization;
using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed record GraphInputPortItem(
    GraphInputPortDefinition Port,
    NodeParameterEditorViewModel? Parameter,
    string? GroupHeader = null,
    string? DisplayName = null,
    bool IsGrouped = false)
{
    public bool HasGroupHeader => !string.IsNullOrEmpty(GroupHeader);
    public string Label => DisplayName ?? Port.Name;
    /// <summary>#172: what an unconnected pin uses instead of a typed value (a Random node's "Particle Seed"), or null.</summary>
    public string? AutomaticText { get; init; }
    public bool HasAutomaticText => AutomaticText is not null;
    public Avalonia.Thickness RowMargin => IsGrouped ? new Avalonia.Thickness(10, 0, 0, 0) : default;
}

public sealed partial class GraphNodeViewModel : ObservableObject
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
    private ExpressionOwner? _expressionOwner;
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
    public ExpressionOwner? ExpressionOwner
    {
        get => _expressionOwner;
        internal set
        {
            if (Equals(_expressionOwner, value)) return;
            _expressionOwner = value;
            OnPropertyChanged();
            OnPropertyChanged(nameof(IsExpressionNode));
        }
    }
    public bool IsExpressionNode => _expressionOwner is not null;
    /// <summary>#621: the value of another node that this hidden constant has.</summary>
    public ParameterReference? ReadsParameter { get; internal set; }
    /// <summary>#621: the constant that this node was, and still looks like, while its number is a formula.</summary>
    public GraphNodeKind? ConstantKind { get; }
    public IReadOnlyList<NodeParameterSnapshot>? Parameters => _parameters;
    public GraphSnapshot? ChildGraph { get; private set; }
    public IReadOnlyList<GroupInstanceValue>? GroupOverrides { get; private set; }
    public GroupAssetReference? GroupAsset { get; private set; }
    // A Procedural Texture or Material opens as Stack or Nodes (CardGraph), not as a group.
    public bool IsGraphGroup => ChildGraph is not null && !ProceduralGraph.IsOwner(BaseDefinition.Kind);
    public bool IsSpawnableGroup => Definition.Kind == GraphNodeKind.SpawnableGroup;
    /// <summary>#180: an Effect node (a Spawnable Group that plays another .lfxproj); null for any other node.</summary>
    public EffectNodeSchema.Link? EffectLink => IsSpawnableGroup ? EffectNodeSchema.TryParse(
        Parameters?.FirstOrDefault(item => item.Id == EffectNodeSchema.ParameterId)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() : null) : null;
    public bool IsEffectNode => EffectLink is not null;
    public bool IsSequence => SequenceSchema.IsSequence(Definition.Kind);
    public bool IsPreviewDebugDraw => Definition.Kind.Value is "DebugText" or "DebugModel";
    public bool IsCpuSpriteDraw => CpuParticleSchema.IsRenderer(Definition.Kind);
    public string CpuSpriteDrawSummary
    {
        get
        {
            if (!IsCpuSpriteDraw) return string.Empty;
            var hasMaterial = _workspace.Connections.Any(c => c.Target == this && c.TargetPortId == "material");
            var animated = Parameters?.FirstOrDefault(p => p.Id == "spriteData")?.Value is { ValueKind: JsonValueKind.Object } data &&
                data.EnumerateObject().Any();
            var summary = LocalizationService.Shared.Get(hasMaterial ? "Sprite.Summary.MaterialPin" : "Sprite.Summary.BuiltIn");
            return animated ? summary + " • " + LocalizationService.Shared.Get("Sprite.Summary.Flipbook") : summary;
        }
    }
    public bool IsVariable => VariableSchema.IsDeclaration(Definition.Kind);
    /// <summary>#359: the memory of a Variable card, or that it needs none.</summary>
    public string VariableSummary => !IsVariable ? string.Empty : _workspace.VariableNeedsMemory(this)
        ? _workspace.CurrentPlace is var place && (NodePlaces.IsCpuStage(place) || NodePlaces.IsGpuStage(place))
            ? LocalizationService.Shared.Get("Variable.Card.Memory", VariableSchema.Bytes(VariableSchema.TypeOf(Parameters)))
            : LocalizationService.Shared.Get("Variable.Card.Once")
        : LocalizationService.Shared.Get("Variable.Card.Unused");
    internal void RefreshVariableSummary() { if (IsVariable) OnPropertyChanged(nameof(VariableSummary)); }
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
    private bool CollectsField => BaseDefinition.Kind.Value is "WorldFieldCollectParticles" or "WorldFieldCollectFluids" or
        LiberaFx.Converter.Cpu.WorldFieldTable.GatherKind;
    // Also a World Field node that reads a Local Field (#120): its lag note.
    public bool IsFieldCollect => CollectsField || FieldReadbackSummary.Length > 0;
    public string FieldReadbackSummary => CollectsField ? _workspace.FieldReadbackSummary(this)
        : BaseDefinition.Kind == GraphWorkspaceViewModel.WorldFieldReadKind ? _workspace.LocalFieldLagSummary(this)
        : LiberaFx.Services.Gpu.GpuParticleEditorService.IsFluid(BaseDefinition.Kind) ? _workspace.FluidLoopSummary(this)
        // #140: Particle Points / Topology Points of GPU particles note how their readers see them.
        : BaseDefinition.Kind.Value is LiberaFx.Converter.Cpu.PointSetTable.ParticlesKind or LiberaFx.Converter.Cpu.PointSetTable.TopologyKind
            ? _workspace.PointSetSourceLag(this) : string.Empty;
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
    // Not both: they are the same text at the same place, and twice over itself it is too strong (seen on half transparent cards, #391).
    public bool ShowGroupHint => IsGraphGroup && !IsSpawnableGroup && !ShowPortType;
    /// <summary>#117: a node whose definition is missing; kept whole, shown with its original type, cannot be exported.</summary>
    public bool IsUnknownNode => UnknownNodes.IsUnknown(BaseDefinition);
    public string UnknownNodeText => !IsUnknownNode ? string.Empty :
        IsUnreadLine ? LocalizationService.Shared.Get("Editor.UnreadLine.Label", UnknownNodes.AboutUnreadLine(_parameters).Text, UnknownNodes.AboutUnreadLine(_parameters).Reason) :
        !IsSealedNode ? LocalizationService.Shared.Get("Editor.UnknownNode.Label", BaseDefinition.Kind.Value) + (UnknownNodes.PackProblem(BaseDefinition.Kind) is { } problem ? "\n" + MissingOperatorTexts.Problem(problem) : "") :
        LocalizationService.Shared.Get("Editor.SealedNode.Label", UnknownNodes.AboutSealed(_parameters).Version, UnknownNodes.AboutSealed(_parameters).Reason);
    public string UnknownNodeHelp => !IsUnknownNode ? string.Empty : LocalizationService.Shared.Get(IsUnreadLine ? "Editor.UnreadLine.Help" : IsSealedNode ? "Editor.SealedNode.Help" : "Editor.UnknownNode.Help");
    private bool IsUnreadLine => UnknownNodes.IsUnreadLine(BaseDefinition.Kind);
    private bool IsSealedNode => UnknownNodes.IsSealed(BaseDefinition.Kind);
    public IBrush UnknownNodeBrush => ThemeSettingsService.EditorBrush("GraphSignal");
    public bool IsGpuParticle => GpuParticleEditorService.IsGpu(Definition.Kind);
    /// <summary>A Vertex Animation shows the middle of its movement (#351), in every graph.</summary>
    internal bool HasFramePicture => !IsUnknownNode && Services.Bake.VertexAnimationCard.Is(BaseDefinition.Kind);
    /// <summary>An image or geometry node shows a small picture of its result; the Result node shows the whole one (#114, #192).</summary>
    public bool HasPicture => HasFramePicture || !IsUnknownNode && (BaseDefinition.PixelOperator is not null || BaseDefinition.GeometryOperator is not null ||
        ProceduralGraph.IsResult(BaseDefinition.Kind));
    /// <summary>#448: an Ease node shows its curve.</summary>
    public bool HasEaseCurve => EaseSchema.Is(BaseDefinition.Kind);
    /// <summary>The example that the picture uses, on a node that reads the particle, a texture slot or the scene; else null.</summary>
    public string? PictureExample => ProceduralPixelGraph.Operator(BaseDefinition.Kind) is { } operation && ProceduralResourceSchema.IsMaterialOnly(operation)
        ? LocalizationService.Shared.Get("Procedural.PictureExample") : null;
    /// <summary>The tooltip of the picture: its example, and that a click switches the look of a single value.</summary>
    public string? PictureTip => (PictureExample, _opaquePicture is null ? null : LocalizationService.Shared.Get("PictureNodes.SingleValues.Click")) switch
    {
        ({ } example, { } click) => example + "\n" + click,
        var (example, click) => example ?? click
    };
    private IImage? _picture;
    private IImage? _opaquePicture;
    private bool? _showsOpaque;
    private string _pictureProblem = "";
    /// <summary>What the card shows. A single value has two looks; the setting chooses until a click on this picture does.</summary>
    public IImage? Picture => _opaquePicture is { } opaque && (_showsOpaque ?? NodePictureSettingsService.Shared.OpaqueSingleValues) ? opaque : _picture;
    /// <summary>Switches the look of this one picture while the graph is open. It is not saved and no step of the history.</summary>
    internal bool SwitchPicture()
    {
        if (_opaquePicture is null) return false;
        _showsOpaque = !(_showsOpaque ?? NodePictureSettingsService.Shared.OpaqueSingleValues);
        OnPropertyChanged(nameof(Picture));
        return true;
    }
    internal void PictureSettingChanged() => OnPropertyChanged(nameof(Picture));
    internal void ForgetPicture()
    {
        _showsOpaque = null;
        SetPicture(null);
    }
    public string PictureProblem => _pictureProblem;
    public bool HasPictureProblem => _pictureProblem.Length > 0;
    private string _pictureNote = "";
    /// <summary>How to read a picture of values, or empty when it is a picture of colours.</summary>
    public string PictureNote => _pictureNote;
    public bool HasPictureNote => _pictureNote.Length > 0;
    private ViewModels.Procedural.PictureCostViewModel? _pictureCosts;
    /// <summary>The costs of the picture this node is part of, or null.</summary>
    internal ViewModels.Procedural.PictureCostViewModel? PictureCosts
    {
        get => _pictureCosts;
        set => SetProperty(ref _pictureCosts, value);
    }
    internal void SetPicture(IImage? picture, string problem = "", float? valueRange = null, IImage? opaque = null)
    {
        var note = valueRange is { } range ? LocalizationService.Shared.Get("Procedural.PictureValues", $"{range:0.###}") : "";
        if (SetProperty(ref _pictureNote, note, nameof(PictureNote))) OnPropertyChanged(nameof(HasPictureNote));
        var tipChanged = opaque is null != _opaquePicture is null;
        if (!ReferenceEquals(_picture, picture) || !ReferenceEquals(_opaquePicture, opaque))
        {
            (_picture, _opaquePicture) = (picture, opaque);
            OnPropertyChanged(nameof(Picture));
        }
        if (tipChanged) OnPropertyChanged(nameof(PictureTip));
        if (SetProperty(ref _pictureProblem, problem, nameof(PictureProblem))) OnPropertyChanged(nameof(HasPictureProblem));
    }
    public bool IsProcedural => ProceduralResourceSchema.IsMetadata(Definition.Kind);
    public bool HasInlineWorkspace => IsGraphGroup && !IsEffectNode && !IsCode || IsGpuParticle || IsProcedural;
    public bool ShowCollapsedResizeGrip => HasInlineWorkspace && !IsInlineExpanded;
    public bool IsComment => Definition.Kind == GraphNodeKind.Comment;
    public bool IsReroute => BaseDefinition.Kind.Value == "Reroute";
    public bool IsNamedRerouteDeclaration => BaseDefinition.Kind.Value == "NamedRerouteDeclaration";
    public bool IsNamedRerouteUsage => BaseDefinition.Kind.Value == "NamedRerouteUsage";
    /// <summary>The value with this name of the graph around a Field graph; null everywhere else.</summary>
    internal (GraphPortCategory Category, string Type)? OuterName(string name) => _workspace.CurrentOuterNames()?.Find(name);
    public bool IsNamedReroute => (IsNamedRerouteDeclaration || IsNamedRerouteUsage) && ConstantKind is null;
    public bool IsAnyReroute => IsReroute || IsNamedRerouteDeclaration || IsNamedRerouteUsage;
    // #621: a constant with a formula is another node inside; its card stays the one of the constant.
    private GraphNodeDefinition ShownDefinition => ConstantKind is { } constant && GraphNodeDefinition.Find(constant) is { } definition ? definition : BaseDefinition;
    public bool ShowStandardNodeBody => !IsComment && !IsReroute;
    public GraphInputPortDefinition? RerouteInputPort => IsReroute ? InputPorts.FirstOrDefault() : null;
    public GraphOutputPortDefinition? RerouteOutputPort => IsReroute ? OutputPorts.FirstOrDefault() : null;
    public bool HasPorts => !IsComment && (!IsGraphGroup ||
        IsSpawnableGroup || Definition.InputPorts is { Count: > 0 } || Definition.OutputPorts is { Count: > 0 });
    // An image node is already as high as its picture, so it repeats its type only when it was renamed.
    public bool ShowPortType => HasPorts && (!IsAnyReroute || ConstantKind is not null) && Definition.Kind != GraphNodeKind.GraphGroup &&
        (!HasPicture || DisplayName != OriginalNodeName);
    /// <summary>What the node is, under the name that the author gave it. A sealed card says what it holds.</summary>
    public string OriginalNodeName => IsCode ? LocalizationService.Shared.Get("Code.Name") : IsUnreadLine ? LocalizationService.Shared.Get("Editor.UnreadLine.Name") : !IsSealedNode ? KindLabel(ShownDefinition)
        : UnknownNodes.AboutSealed(_parameters).Kind is var inside && GraphNodeDefinition.TryFind(inside, out var known) ? KindLabel(known!) : inside;
    private static string KindLabel(GraphNodeDefinition definition) => LocalizationService.Shared.GetNodeLabel(definition.DisplayNameKey, definition.Name);
    public int InputColumnSpan => Definition.OutputPorts is not null && OutputPorts.Count == 0 ? 3 : 1;
    // These are authored sources. Keep old relay connections readable in saved projects,
    // but do not offer an input connector on new constant/event nodes.
    public bool HasUnnamedInput => HasPorts && Definition.InputPorts is null &&
        BaseDefinition.Kind.Value is not ("Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Int32" or "Bool" or "Signal" or "OwnerMatrix");
    public bool HasVisibleUnnamedInput => HasUnnamedInput && (IsAdvancedExpanded ||
        !Definition.IsAdvancedInput(null) || _workspace.Connections.Any(c => c.Target == this && c.TargetPortId is null));
    public bool HasCustomInputs => HasPorts && ConstantKind is null && Definition.InputPorts is { Count: > 0 };
    public bool ShowInlineDynamicInputs => HasDynamicInputs;
    public bool ShowInlineDynamicOutputs => HasDynamicOutputs;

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
    // The picture of a comment grows with its frame, from 160 x 120 to 320 x 240.
    public double CommentPictureWidth => Math.Clamp(CommentWidth / 4, 160, 320);
    public double CommentPictureHeight => CommentPictureWidth * .75;
    public double RenderedWidth => IsComment ? CommentWidth : IsReroute ? 24 : IsInlineExpanded ? InlineWidth : CalculatedNodeWidth;

    /// <summary>No card is wider, except a comment and one that shows its graph.</summary>
    internal const double MaxCardWidth = 620;
    private double CalculatedNodeWidth
    {
        get
        {
            var maxInput = HasCustomInputs
                ? VisibleInputPorts.Select(p => p.Name.Length).DefaultIfEmpty(0).Max()
                : (HasVisibleUnnamedInput ? 6 : 0);
            var maxOutput = HasCustomOutputs
                ? VisibleOutputPorts.Select(p => p.Name.Length).DefaultIfEmpty(0).Max()
                : (HasUnnamedOutput ? 6 : 0);
            var left = maxInput > 0 ? maxInput * 7.5 + 32 : 0;
            var right = maxOutput > 0 ? maxOutput * 7.5 + 32 : 0;
            var needed = (left > 0 && right > 0)
                ? Math.Max(left, right) * 2 + 28
                : left + right + 28;
            var inlineMin = 0.0;
            foreach (var p in VisibleInlineParameters)
            {
                inlineMin = Math.Max(inlineMin, p.Type switch
                {
                    "vector4" => 340,
                    "vector3" => 260,
                    "vector2" => 190,
                    _ => 0
                });
            }
            foreach (var item in VisibleInputPortItems)
            {
                if (item.Parameter is { HasConnection: false } p)
                    inlineMin = Math.Max(inlineMin, p.Type switch
                    {
                        "vector4" => 360,
                        "vector3" => 280,
                        "vector2" => 210,
                        _ => 0
                    });
            }
            var inlineWithOutputs = inlineMin > 0 && right > 0 ? inlineMin + right + 20 : inlineMin;
            var headerButtonsWidth =
                (HasInlineWorkspace ? 58.0 : 0.0) +
                (IsVisibilityToggleable ? 56.0 : 0.0) +
                (HasExpandableParameters ? 30.0 : 0.0) +
                (HasAdvanced ? 76.0 : 0.0) +
                (HasReferences ? Services.CardPictures.PictureRow.Button : 0.0);
            var headerMinWidth = 16.0 + Math.Clamp(DisplayName.Length * 7.8 + 12.0, 64.0, 180.0) + headerButtonsWidth;
            var minWidth = Math.Max(
                !HasConstantEditor && VisibleInputPortItems.Any(item => item.Parameter is not null) ? 280.0 : NodeWidth,
                Math.Max(inlineWithOutputs, Math.Max(headerMinWidth, IsCode ? Services.Project.CardSize.CodeWidth : 0)));
            return Math.Clamp(Math.Ceiling(Math.Max(needed, inlineWithOutputs)), minWidth, MaxCardWidth);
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
        RaiseCode();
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
    // Per-comment font: empty / 0 follow Settings → Appearance.
    public string CommentFontFamily => IsComment && Definition.Parameters.FirstOrDefault(item => item.Id == "fontFamily") is { } font
        ? GetParameterValue(font).GetString() ?? "" : "";
    public double CommentFontSize => IsComment && Definition.Parameters.FirstOrDefault(item => item.Id == "fontSize") is { } size
        && GetParameterValue(size).TryGetDouble(out var value) && value > 0 ? Math.Clamp(value, 6, 96) : 0;
    public bool HasParameters => InlineParameters.Count > 0;
    public bool HasConstantEditor => ShownDefinition.Kind.Value is
        "Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Int32" or "Bool";
    public bool HasExpandableParameters => HasParameters && !HasConstantEditor;
    public IReadOnlyList<NodeParameterEditorViewModel> InlineParameters { get; private set; }
    public IReadOnlyList<NodeParameterEditorViewModel> VisibleInlineParameters =>
        InlineParameters.Where(parameter => parameter.IsInUse && (!parameter.IsAdvanced || IsAdvancedExpanded || parameter.HasConnection)).ToArray();
    public IReadOnlyList<NodeParameterEditorViewModel> ConnectedAdvancedInlineParameters =>
        InlineParameters.Where(parameter => parameter.IsAdvanced && parameter.HasConnection).ToArray();
    public bool ShowConnectedAdvancedInlineParameters =>
        !IsDetailsExpanded && !HasConstantEditor && ConnectedAdvancedInlineParameters.Count > 0;
    internal double RenderedHeight { get; set; } = 80;
    private Dictionary<string, Point> _inputAnchors = [];
    private Dictionary<string, Point> _outputAnchors = [];
    // The place of a pin as its card has drawn it; reckoned only until then, because every wire asks at each drawing (#364).
    internal Point InputAnchor(string? id) => _inputAnchors.TryGetValue(id ?? "", out var drawn) ? drawn
        : new Point(PortHorizontalOffset, PortCenterOffset + InputPortOffset(id));
    internal Point OutputAnchor(string? id) => _outputAnchors.TryGetValue(id ?? "", out var drawn) ? drawn
        : new Point(RenderedWidth - PortHorizontalOffset, PortCenterOffset + OutputPortOffset(id));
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
        (HasUnnamedInput && Definition.IsAdvancedInput(null)) ||
        (Definition.InputPorts?.Any(port => Definition.IsAdvancedInput(port.Id)) ?? false) ||
        OutputPorts.Any(port => port.Advanced);

    /// <summary>Its inputs follow its wires: a wire can show the next one.</summary>
    internal bool HasGrowingInputs => BaseDefinition.Kind == GraphNodeKind.GraphGroup || CpuParticleSchema.IsContainer(BaseDefinition.Kind) || NodePlaces.IsGpuStage(_workspace.CurrentPlace) || BaseDefinition.InputPorts?.Any(port => port.After is not null || port.EnabledWhen is not null) == true;

    // A texture has no surface, so its Result shows no Normal (#490).
    private bool IsTextureResult => ProceduralPixelGraph.IsResult(BaseDefinition.Kind) &&
        _workspace.CanvasCardOwner is { } owner && ProceduralResourceSchema.Name(owner.Kind) == "ProceduralTexture";

    // #562: a Signal that no wire uses is not shown where the card runs on the GPU; one with a wire stays as it is.
    private bool IsOffOnGpu(GraphPortCategory? category) => (category ?? BaseDefinition.PortCategory) == GraphPortCategory.Signal && (RunsOnSetting.OnGpu(Parameters, Name) && CpuParticleSchema.IsContainer(BaseDefinition.Kind) ||
        BaseDefinition.PortCategory != GraphPortCategory.Signal && NodePlaces.IsGpuStage(_workspace.CurrentPlace));

    private bool IsWired(string port) => _workspace.Connections.Any(connection => connection.Target == this && connection.TargetPortId == port);

    public IReadOnlyList<GraphInputPortDefinition> VisibleInputPorts => ConstantKind is not null ? [] : InputPorts.Where(port =>
        !(port.Hidden && !IsWired(port.Id)) && !(IsOffOnGpu(port.Category) && !IsWired(port.Id)) && !(IsTextureResult && port.Id == ProceduralPixelGraph.NormalPort && !IsWired(port.Id)) && (port.After is not { } before || IsWired(port.Id) || IsWired(before)) &&
        (port.EnabledWhen is not { } condition || IsWired(port.Id) || condition.IsMet(GetParameterValue(Definition.Parameters.First(item => item.Id == condition.Parameter)))) &&
        !(IsGpuParticle && port.Id == "emitterPosition" &&
          !_workspace.Connections.Any(connection => connection.Target == this && connection.TargetPortId == port.Id)) &&
        (IsAdvancedExpanded || !Definition.IsAdvancedInput(port.Id) ||
         _workspace.Connections.Any(connection => connection.Target == this && connection.TargetPortId == port.Id))).ToArray();

    public IReadOnlyList<GraphInputPortItem> VisibleInputPortItems
    {
        get
        {
            var ports = VisibleInputPorts;
            if (ports.Count == 0) return [];
            var split = new (string? Prefix, string Label)[ports.Count];
            for (var i = 0; i < ports.Count; i++)
                split[i] = ports[i].SplitName();

            var items = new GraphInputPortItem[ports.Count];
            var inExplicitGroup = false;
            var index = 0;
            while (index < ports.Count)
            {
                var port = ports[index];
                var parameter = InlineParameters.FirstOrDefault(p => p.Id == port.Id);
                if (port.HasGroupHeader)
                {
                    inExplicitGroup = true;
                    items[index] = new GraphInputPortItem(port, parameter, port.GroupHeader, port.Name, IsGrouped: true);
                    index++;
                    continue;
                }
                if (inExplicitGroup)
                {
                    items[index] = new GraphInputPortItem(port, parameter, null, port.Name, IsGrouped: true);
                    index++;
                    continue;
                }
                if (split[index].Prefix is { } prefix)
                {
                    var end = index + 1;
                    while (end < ports.Count && !ports[end].HasGroupHeader &&
                           string.Equals(split[end].Prefix, prefix, StringComparison.Ordinal))
                        end++;
                    for (var j = index; j < end; j++)
                    {
                        var p = ports[j];
                        var param = InlineParameters.FirstOrDefault(item => item.Id == p.Id);
                        items[j] = new GraphInputPortItem(p, param, j == index ? prefix : null, split[j].Label, IsGrouped: true);
                    }
                    index = end;
                    continue;
                }
                // The number of a Group Input stays under "▸", so that its card has the size it had without the pin Default (CardSize).
                items[index] = new GraphInputPortItem(port, GroupBoundarySchema.IsInput(Definition.Kind) ? null : parameter);
                index++;
            }
            return WithAutomaticSeed(items);
        }
    }

    // #172: in a CPU stage or CPU Render Graph an unconnected Random Seed is the particle's; show that, not a number.
    private GraphInputPortItem[] WithAutomaticSeed(GraphInputPortItem[] items)
    {
        if (!ParticleRandomLowering.IsRandom(Definition.Kind) ||
            !ParticleRandomLowering.HasAutomaticSeed(_workspace.CurrentPlace)) return items;
        for (var i = 0; i < items.Length; i++)
        {
            if (items[i].Port.Id != "seed" ||
                _workspace.Connections.Any(connection => connection.Target == this && connection.TargetPortId == "seed")) continue;
            items[i] = items[i] with
            {
                Parameter = null,
                AutomaticText = LocalizationService.Shared.Get(ParticleRandomLowering.UsesParticleSeed(_workspace.CurrentPlace)
                    ? "QuaternionRandom.ParticleSeed" : "PreviewMotion.CopySeed")
            };
        }
        return items;
    }

    public IReadOnlyList<GraphOutputPortDefinition> VisibleOutputPorts => OutputPorts.Where(port =>
        (IsAdvancedExpanded || !Definition.IsAdvancedOutput(port.Id)) && !IsOffOnGpu(port.Category) ||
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
            return (MathPrecisionSummary() ?? LocalizationService.Shared.Get("Panels.AdvancedSummary", changed, connected, errors)) +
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
        OnPropertyChanged(nameof(HasVisibleUnnamedInput));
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
            // #359: the closed card says which variable it is.
            if (Name == BaseDefinition.Name && (VariableSchema.Is(BaseDefinition.Kind) ? VariableSchema.NameOf(Parameters, BaseDefinition.Kind) :
                ParticleAttributeSchema.IsUse(BaseDefinition.Kind) ? ParticleAttributeSchema.NameOf(Parameters) : "") is { Length: > 0 } variable)
                return $"{text.GetNodeLabel(BaseDefinition.DisplayNameKey, Name)}: {variable}";
            return Name == ShownDefinition.Name ? text.GetNodeLabel(ShownDefinition.DisplayNameKey, Name) : Name;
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
    public string? DiagnosticToolTip => string.Join(Environment.NewLine, new[] { _diagnosticText, NotDrawnText == _diagnosticText ? "" : NotDrawnText, NeverDrawnText }.Where(text => text.Length != 0)) is { Length: > 0 } tip ? tip : null;
    public string Description => LocalizationService.Shared.GetOrDefault(Definition.DescriptionKey, string.Empty);
    public string HeaderHelp => string.Join(Environment.NewLine, new[] { Description, DiagnosticText, NotDrawnText == DiagnosticText ? "" : NotDrawnText, NeverDrawnText }
        .Where(text => !string.IsNullOrEmpty(text)));
    public string? HeaderHelpToolTip => string.IsNullOrEmpty(HeaderHelp) ? null : HeaderHelp;
    internal void RefreshLocalizedText()
    {
        RefreshGlobalGameIo();
        if (_notDrawn is not null || _isNeverDrawn) RaiseNotDrawnText();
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
        OnPropertyChanged(nameof(UnknownNodeText));
        OnPropertyChanged(nameof(UnknownNodeHelp));
        OnPropertyChanged(nameof(PictureExample));
        OnPropertyChanged(nameof(PictureTip));
        OnPropertyChanged(nameof(LifecycleRoleLabel));
        OnPropertyChanged(nameof(LifecycleSummary));
        OnPropertyChanged(nameof(LifecycleSummaryHelp));
        OnPropertyChanged(nameof(PreviewSignalSendHelp));
        OnPropertyChanged(nameof(PreviewDebugDrawStatus));
        OnPropertyChanged(nameof(CpuSpriteDrawSummary));
        OnPropertyChanged(nameof(FieldReadbackSummary));
        RefreshAdvancedPresentation();
    }
    internal void RefreshWidth() => OnPropertyChanged(nameof(RenderedWidth));
    internal void RefreshLifecyclePresentation()
    {
        OnPropertyChanged(nameof(PreviewDebugDrawStatus));
        OnPropertyChanged(nameof(CpuSpriteDrawSummary));
        OnPropertyChanged(nameof(FieldReadbackSummary));
        OnPropertyChanged(nameof(LifecycleSummary));
        OnPropertyChanged(nameof(LifecycleSummaryHelp));
        RefreshVariableSummary();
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
        IReadOnlyList<SignalTimelineKey>? signalKeys = null,
        ExpressionOwner? expressionOwner = null,
        ParameterReference? readsParameter = null,
        GraphNodeKind? constantKind = null)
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
        _expressionOwner = expressionOwner;
        ReadsParameter = readsParameter;
        ConstantKind = constantKind;
        ChildGraph = definition.Kind == GraphNodeKind.GraphGroup || definition.Kind == GraphNodeKind.SpawnableGroup ||
            (CpuParticleSchema.HasChild(definition.Kind) || GpuParticleEditorService.IsGpu(definition.Kind))
            ? childGraph ?? (ProceduralGraph.IsOwner(definition.Kind) ? ProceduralGraph.CreateDefault(definition.Kind, Id) :
                CpuParticleSchema.HasChild(definition.Kind) ? CpuParticleSchema.CreateChild(definition.Kind) :
                definition.Kind == GraphNodeKind.SpawnableGroup ? GraphDefaults.CreateEffect() : new GraphSnapshot([], []))
            // What an unknown node holds is kept as it is.
            : UnknownNodes.IsUnknown(definition) ? childGraph : null;
        if (ParticleEmission.IsContainer(definition.Kind))
            ChildGraph = ParticleEmission.Complete(new GraphSnapshot([new GraphNodeSnapshot(Id, definition.Kind, name, x, y, definition.PortType, definition.PortCategory, ChildGraph: ChildGraph, Parameters: parameters)], [])).Nodes[0].ChildGraph;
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
            OnPropertyChanged(nameof(ShowPortType));
            OnPropertyChanged(nameof(ShowGroupHint));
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
            // A Ribbon renderer shows Points only while it names no ◆ topology.
            string? TopologyName(IReadOnlyList<NodeParameterSnapshot>? values) =>
                values?.FirstOrDefault(item => item.Id == TopologyLayer.DrawParameter)?.Value is { ValueKind: JsonValueKind.String } name
                    ? name.GetString() : null;
            var topologyChanged = RibbonRendererSchema.Is(_baseDefinition.Kind) &&
                string.IsNullOrEmpty(TopologyName(oldParameters)) != string.IsNullOrEmpty(TopologyName(_parameters));
            if (!SchemaValuesEqual(oldSchema, SchemaValue(_parameters)) || IsAnyReroute || topologyChanged)
                RefreshEffectiveDefinition();
            if (CpuParticleSchema.IsContainer(_baseDefinition.Kind) && RunsOnSetting.OnGpu(oldParameters, Name) != RunsOnSetting.OnGpu(_parameters, Name))
            {
                // #562: a setting or a Signal pin that only one side has.
                RefreshInlineParameters(_definition);
                OnPropertyChanged(nameof(HasParameters));
                OnPropertyChanged(nameof(VisibleInputPortItems));
                OnPropertyChanged(nameof(VisibleInputPorts));
                OnPropertyChanged(nameof(VisibleOutputPorts));
            }
            foreach (var parameter in InlineParameters) parameter.Refresh();
            _workspace.FollowReadValues(this);
            OnPropertyChanged(nameof(DisplayName));
            OnPropertyChanged(nameof(ShowPortType));
            OnPropertyChanged(nameof(ShowGroupHint));
            OnPropertyChanged(nameof(CommentText));
            OnPropertyChanged(nameof(CommentStyle));
            OnPropertyChanged(nameof(HasFormattedComment));
            OnPropertyChanged(nameof(CommentFontFamily));
            OnPropertyChanged(nameof(CommentFontSize));
            OnPropertyChanged(nameof(CommentWidth));
            OnPropertyChanged(nameof(CommentPictureWidth));
            OnPropertyChanged(nameof(CommentPictureHeight));
            OnPropertyChanged(nameof(CommentHeight));
            OnPropertyChanged(nameof(RenderedWidth));
            OnPropertyChanged(nameof(IsLocked));
            RefreshInlinePresentation();
            RefreshLifecyclePresentation();
            RefreshAdvancedPresentation();
            RefreshGlobalGameIo();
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
        RefreshInlineParameters(effective);
        OnPropertyChanged(nameof(InputPorts));
        OnPropertyChanged(nameof(VisibleInputPortItems));
        OnPropertyChanged(nameof(HasCustomInputs));
        OnPropertyChanged(nameof(HasUnnamedInput));
        OnPropertyChanged(nameof(HasParameters));
        OnPropertyChanged(nameof(OutputPorts));
        OnPropertyChanged(nameof(RenderedWidth));
        OnPropertyChanged(nameof(HasCustomOutputs));
        OnPropertyChanged(nameof(HasUnnamedOutput));
        OnPropertyChanged(nameof(CanAddSequenceOutput));
        OnPropertyChanged(nameof(CanRemoveSequenceOutput));
        OnPropertyChanged(nameof(CanAddDynamicInput));
        OnPropertyChanged(nameof(CanRemoveDynamicInput));
        OnPropertyChanged(nameof(CanAddDynamicOutput));
        OnPropertyChanged(nameof(CanRemoveDynamicOutput));
        AddSequenceOutputCommand.NotifyCanExecuteChanged();
        RemoveSequenceOutputCommand.NotifyCanExecuteChanged();
        AddDynamicInputCommand.NotifyCanExecuteChanged();
        RemoveDynamicInputCommand.NotifyCanExecuteChanged();
        AddDynamicOutputCommand.NotifyCanExecuteChanged();
        RemoveDynamicOutputCommand.NotifyCanExecuteChanged();
        RefreshAdvancedPresentation();
    }

    private void RefreshInlineParameters(GraphNodeDefinition effective)
    {
        var visible = VisibleParameters(effective);
        if (visible.Select(parameter => parameter.Id).SequenceEqual(InlineParameters.Select(editor => editor.Id)) &&
            SelectSchema.IsNode(effective.Kind)) return;
        foreach (var parameter in InlineParameters) parameter.Dispose();
        InlineParameters = visible.Select(parameter => new NodeParameterEditorViewModel(_workspace, this, parameter)).ToArray();
        OnPropertyChanged(nameof(InlineParameters));
    }

    /// <summary>The values that a row stands for: of a constant with a formula, the one of the constant.</summary>
    internal IReadOnlyList<NodeParameterDefinition> RowParameters => ConstantKind is not null ? ShownDefinition.Parameters : Definition.Parameters;

    internal void ApplyResolvedDefinition(GraphNodeDefinition definition)
    {
        if (definition == _definition) return;
        if (definition with { InputPorts = null, OutputPorts = null } == _definition with { InputPorts = null, OutputPorts = null } &&
            (definition.InputPorts is null && _definition.InputPorts is null ||
             definition.InputPorts is not null && _definition.InputPorts is not null && definition.InputPorts.SequenceEqual(_definition.InputPorts)) &&
            (definition.OutputPorts is null && _definition.OutputPorts is null ||
             definition.OutputPorts is not null && _definition.OutputPorts is not null && definition.OutputPorts.SequenceEqual(_definition.OutputPorts))) return;
        _definition = definition;
        if (SelectSchema.IsNode(definition.Kind)) RefreshInlineParameters(definition); // #359: a Bool or a Matrix has no number on its pin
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
        OnPropertyChanged(nameof(HasUnnamedInput));
        OnPropertyChanged(nameof(HasUnnamedOutput));
        RefreshLocalizedText();
    }

    internal static GraphNodeDefinition EffectiveDefinition(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? parameters, GraphSnapshot? childGraph) =>
        GroupBoundarySchema.Effective(SpawnableGroupSchema.Effective(
            DynamicPinSchema.Effective(SequenceSchema.Effective(GameIoSchema.Effective(
                RenderNodeSchema.Effective(definition, parameters), parameters), parameters), parameters),
            childGraph), childGraph);

    /// <summary>#416: Random from of a Random node, in a graph that gets its random numbers from another one.</summary>
    internal bool HasNoSeedSource(GraphNodeKind kind, string parameter) => parameter == SystemSeedSetting.ParameterId && ParticleRandomLowering.IsRandom(kind) &&
        !SystemSeedSetting.RandomWorksAt(_workspace.CurrentPlace);

    private IReadOnlyList<NodeParameterDefinition> VisibleParameters(GraphNodeDefinition definition) =>
        ConstantKind is not null ? ShownDefinition.Parameters : definition.Parameters.Where(parameter =>
            !parameter.Hidden && !(parameter.EnabledWhen is { Parameter: RunsOnSetting.ParameterId } side && !side.IsMet(GetParameterValue(definition.Parameters.First(item => item.Id == RunsOnSetting.ParameterId)))) &&
            !SharedPointCard.HasNoField(definition.Kind, parameter.Id) && !HasNoSeedSource(definition.Kind, parameter.Id) &&
            (!IsGpuParticle || parameter.Type != "gpuState") &&
            (!IsSequence || parameter.Id != SequenceSchema.OutputCountParameter) &&
            (parameter.Id != ProceduralPixelGraph.NormalIsParameter || !IsTextureResult) &&
            (!ProceduralPixelGraph.IsResult(definition.Kind) || !ProceduralPixelGraph.IsRepeatParameter(parameter.Id) || IsTextureResult) &&
            (!IsComment || parameter.Id is not ("image" or "width" or "height")) &&
            (!SelectSchema.IsNode(definition.Kind) || SelectSchema.ShowsNumber(definition, parameter.Id)) &&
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
        OnPropertyChanged(nameof(CommentPictureWidth));
        OnPropertyChanged(nameof(CommentPictureHeight));
        OnPropertyChanged(nameof(RenderedWidth));
    }

    internal void CancelCommentSize()
    {
        _previewWidth = null;
        _previewHeight = null;
        OnPropertyChanged(nameof(CommentWidth));
        OnPropertyChanged(nameof(CommentHeight));
        OnPropertyChanged(nameof(CommentPictureWidth));
        OnPropertyChanged(nameof(CommentPictureHeight));
        OnPropertyChanged(nameof(RenderedWidth));
    }

    private double CommentNumber(string id, double fallback, double min, double max)
    {
        if (!IsComment) return fallback;
        var definition = Definition.Parameters.FirstOrDefault(item => item.Id == id);
        return definition is null ? fallback : Math.Clamp(GetParameterValue(definition).GetDouble(), min, max);
    }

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
