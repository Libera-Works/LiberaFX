using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using System.Text.Json;
using System.ComponentModel;

namespace LiberaFx.ViewModels.Panels;

public enum GpuTopologyStatus { Ready, ContainerMissing, DraftUnsupported }

public sealed partial class GpuWorkspaceViewModel : ObservableObject, IDisposable
{
    public GraphWorkspaceViewModel Graph { get; }
    public Guid ContainerId { get; }
    public GpuEditorState State { get; private set; }
    private string? _kernelId;
    public string? KernelId { get => _kernelId; private set => SetProperty(ref _kernelId, value); }
    public KernelGraph? Kernel => State.Program.Kernels.SingleOrDefault(k => k.Id == KernelId);
    // Where this GPU Particle sits in the document, then the open kernel.
    public string Breadcrumb
    {
        get
        {
            var parts = Graph.Breadcrumbs.Select(crumb => crumb.Name).ToList();
            if (Graph.Nodes.FirstOrDefault(n => n.Id == ContainerId)?.Name is { Length: > 0 } name &&
                (parts.Count == 0 || parts[^1] != name))
                parts.Add(name);
            if (Kernel is { } k) parts.Add(k.Id);
            return string.Join(" › ", parts);
        }
    }
    // Scene Depth reads are World Field nodes on a Scene Depth Field; the op itself is produced at compile.
    public IReadOnlyList<GpuOperationDescriptor> Palette =>
        [.. GpuOperationRegistry.Operations.Values.Where(d => d.Op != GpuOp.SceneDepth && GpuNodeCards.IsListed(d.Op, Kernel?.Stage)), .. ProjectNodePacks.Usable.Select(item => item.Descriptor)];
    private IReadOnlyList<GpuDiagnostic>? _diagnostics;
    private string? _text;
    private JsonElement? _stateValue;
    private JsonElement? _topologyValue;
    private GraphSnapshot? _particleGraph;
    private bool _canRemoveTopologyDraft;
    private bool _statusIsTopologyError;
    private Dictionary<string, GpuPosition>? _defaultPositions;
    public IReadOnlyList<GpuDiagnostic> Diagnostics => _diagnostics ??= GpuParticleEditorService.Diagnostics(State, ParticleGraph);
    private string _status = "";
    public string Status
    {
        get => _statusIsTopologyError ? TopologyErrorMessage ?? _status : _status;
        private set => _status = value;
    }
    /// <summary>The state with the nodes of the Graph Groups in the place of their cards, or as it is when one of them has a problem (Diagnostics).</summary>
    public GpuEditorState ExpandedState
    {
        get { try { return GpuKernelGroups.Expand(State, ParticleGraph); } catch (Exception error) when (error is System.IO.InvalidDataException or GpuValidationException) { return State; } }
    }
    /// <summary>The graph of this GPU Particle: its renderers, and the Graph Groups of its kernels.</summary>
    public GraphSnapshot? ParticleGraph => Graph.Nodes.FirstOrDefault(node => node.Id == ContainerId)?.ChildGraph;
    public event EventHandler? Refreshed;
    public event EventHandler? LayoutChanged;
    public event EventHandler? StatusChanged;
    public GpuWorkspaceViewModel(GraphWorkspaceViewModel graph, Guid container)
    {
        Graph = graph; ContainerId = container;
        State = GpuKernelGroups.WithPins(GpuParticleEditorService.ReadState(graph.GetNode(container)), graph.GetNode(container).ChildGraph);
        _stateValue = StateValue(graph.GetNode(container));
        _topologyValue = TopologyValue(graph.GetNode(container));
        _particleGraph = ParticleGraph;
        _canRemoveTopologyDraft = CanRemoveTopologyDraft;
        graph.History.StateChanged += OnHistoryChanged;
        graph.PropertyChanged += OnGraphChanged;
        if (graph.NodeDefinitions is { } definitions) definitions.PacksChanged += OnNodePacksChanged;
    }
    /// <summary>Counts the changes of the project's node packs: a node of one may have other inputs, or be missing now.</summary>
    public int PackRevision { get; private set; }
    private void OnNodePacksChanged(object? sender, EventArgs e)
    {
        PackRevision++;
        _diagnostics = null;
        _text = null;
        Refreshed?.Invoke(this, EventArgs.Empty);
    }
    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName != nameof(GraphWorkspaceViewModel.IsReadOnly)) return;
        var canRemove = CanRemoveTopologyDraft;
        if (canRemove == _canRemoveTopologyDraft) return;
        _canRemoveTopologyDraft = canRemove;
        Refreshed?.Invoke(this, EventArgs.Empty);
    }
    private void OnHistoryChanged(object? sender, EventArgs e)
    {
        var node = Graph.Nodes.FirstOrDefault(n => n.Id == ContainerId);
        if (node is null) { Refreshed?.Invoke(this, EventArgs.Empty); return; }
        var value = StateValue(node);
        var topology = TopologyValue(node);
        var topologyChanged = !Same(_topologyValue, topology);
        _topologyValue = topology;
        if (topologyChanged)
        {
            _statusIsTopologyError = false;
            Status = "";
            StatusChanged?.Invoke(this, EventArgs.Empty);
        }
        var canRemove = CanRemoveTopologyDraft;
        var canRemoveChanged = canRemove != _canRemoveTopologyDraft;
        _canRemoveTopologyDraft = canRemove;
        // #360: an edit inside a Graph Group of a kernel changes the pins and names on its card.
        var groupsChanged = !ReferenceEquals(_particleGraph, node.ChildGraph) && GpuGroupCards.HasAny(State.Program);
        _particleGraph = node.ChildGraph;
        if (Same(_stateValue, value) && !groupsChanged)
        {
            if (topologyChanged || canRemoveChanged) Refreshed?.Invoke(this, EventArgs.Empty);
            return;
        }
        var layoutOnly = !groupsChanged && !topologyChanged && !canRemoveChanged && SameProperty(_stateValue, value, "program") &&
            SameProperty(_stateValue, value, "drafts") && SameProperty(_stateValue, value, "resourceAssetPaths") &&
            SameProperty(_stateValue, value, "rendererSettings") &&
            SameOptionalProperty(_stateValue, value, "fluid2D") &&
            SameOptionalProperty(_stateValue, value, "fluid3D") &&
            SameOptionalProperty(_stateValue, value, "fluidRenderer") &&
            SameOptionalProperty(_stateValue, value, "generatedResources") &&
            SameOptionalProperty(_stateValue, value, "generatedConsumers") &&
            SameOptionalProperty(_stateValue, value, "fluidAutomaticPlane") &&
            SameOptionalProperty(_stateValue, value, "resourcePlanDraft");
        State = GpuKernelGroups.WithPins(GpuParticleEditorService.ReadState(node), node.ChildGraph);
        _stateValue = value;
        if (layoutOnly) LayoutChanged?.Invoke(this, EventArgs.Empty);
        else
        {
            _defaultPositions = null;
            _diagnostics = null;
            _text = null;
            Refreshed?.Invoke(this, EventArgs.Empty);
        }
    }
    private static JsonElement? StateValue(GraphNodeViewModel node) =>
        node.Parameters?.FirstOrDefault(p => p.Id == GpuParticleEditorService.ParameterId)?.Value;
    private static JsonElement? TopologyValue(GraphNodeViewModel node) =>
        node.Parameters?.FirstOrDefault(p => p.Id == ParticleTopology.ParameterId)?.Value;
    private static bool Same(JsonElement? left, JsonElement? right) =>
        left is null && right is null || left is { } a && right is { } b && JsonElement.DeepEquals(a, b);
    private static bool SameProperty(JsonElement? left, JsonElement? right, string property) =>
        left is { ValueKind: JsonValueKind.Object } a && right is { ValueKind: JsonValueKind.Object } b &&
        a.TryGetProperty(property, out var av) && b.TryGetProperty(property, out var bv) &&
        JsonElement.DeepEquals(av, bv);
    private static bool SameOptionalProperty(JsonElement? left, JsonElement? right, string property)
    {
        if (left is not { ValueKind: JsonValueKind.Object } a || right is not { ValueKind: JsonValueKind.Object } b)
        {
            return false;
        }
        var hasLeft = a.TryGetProperty(property, out var av);
        var hasRight = b.TryGetProperty(property, out var bv);
        return hasLeft == hasRight && (!hasLeft || JsonElement.DeepEquals(av, bv));
    }
    public void EnterKernel(string id)
    {
        if (State.IsFluid)
        {
            throw new InvalidOperationException("Fluids use fixed resource passes, not particle kernels.");
        }
        if (!State.Program.Kernels.Any(k => k.Id == id)) throw new ArgumentException("Kernel not found.");
        KernelId = id; _text = null; _defaultPositions = null; Refreshed?.Invoke(this, EventArgs.Empty);
    }
    public void Back() { KernelId = null; _text = null; Refreshed?.Invoke(this, EventArgs.Empty); }
    // Nodes whose output can feed input of target (a wire dragged from an input).
    public IReadOnlySet<string> CompatibleSources(string targetId, int input)
    {
        var valid = new HashSet<string>(StringComparer.Ordinal);
        if (Kernel is not { } kernel || Graph.IsReadOnly) return valid;
        foreach (var node in kernel.Nodes)
            if (node.Id != targetId && CompatibleInputs(node.Id).Contains((targetId, input))) valid.Add(node.Id);
        return valid;
    }

    public IReadOnlySet<(string Node, int Input)> CompatibleInputs(string sourceId)
    {
        var valid = new HashSet<(string, int)>();
        if (Kernel is not { } kernel || Graph.IsReadOnly) return valid;
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        if (!nodes.TryGetValue(sourceId, out var source) || GpuVariables.HasNoOutput(source.Op) || source.Op == GpuOp.Group) return valid;
        var ancestors = new HashSet<string>(StringComparer.Ordinal);
        var pending = new Stack<string>(); pending.Push(sourceId);
        while (pending.TryPop(out var id))
            if (ancestors.Add(id) && nodes.TryGetValue(id, out var ancestor))
                foreach (var input in ancestor.Inputs) pending.Push(input);
        foreach (var target in kernel.Nodes.Where(node => !ancestors.Contains(node.Id) && node.Op != GpuOp.GroupOutput))
        {
            if (target.Op == GpuOp.Group)
            {
                for (var pin = 0; pin < target.Inputs.Count; pin++) if (GpuKernelGroups.Takes(ParticleGraph, target, pin, source.Type)) valid.Add((target.Id, pin));
                continue;
            }
            var count = Math.Max(target.Inputs.Count, GpuOperationRegistry.Describe(target.Op).MinInputs);
            for (var input = 0; input < count; input++)
            {
                var type = target.Op == GpuOp.Choose ? GpuSelect.TypeOf(kernel, target, input, source.Type) : target.Type;
                if (type == GpuType.Matrix) continue;
                var defaults = GpuOperationRegistry.GetDefaultInputs(target.Op, type);
                var types = Enumerable.Range(0, count).Select(index => index == input ? source.Type :
                    index < target.Inputs.Count && nodes.TryGetValue(target.Inputs[index], out var connected) ? connected.Type :
                    index < defaults.Count ? defaults[index].DefaultType : GpuType.Float).ToArray();
                var result = target.Op == GpuOp.SampleFlowMap ? source.Type : type;
                if (GpuOperatorNames.IsMissing(target.Op) || GpuOperationRegistry.TypesMatch(target.Op, result, types)) valid.Add((target.Id, input));
            }
        }
        return valid;
    }
    /// <summary>The document with another shape at a Spawn step of this particle.</summary>
    internal GraphSnapshot WithSpawnShape(GraphSnapshot root, string step, GpuSpawnShapeSettings shape)
    {
        var state = GpuParticleEditorService.ReadState(Graph.GetNode(ContainerId));
        var program = state.Program with { Flow = state.Program.Flow.Select(flow => flow.Id == step ? flow with { SpawnShape = shape } : flow).ToList() };
        return GraphWorkspaceViewModel.WithParameters(root, ContainerId, new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(state with { Program = program }, GpuParticleEditorService.Json)));
    }
    public void Edit(GpuEdit first, params GpuEdit[] remaining)
    {
        GpuParticleEditorService.Apply(Graph, ContainerId, [first, .. remaining]);
    }
    /// <summary>#359: a Variable becomes a custom attribute, or the attribute that a Read names a variable, in one undo step.</summary>
    public void ConvertVariable(string nodeId)
    {
        if (Kernel is not { } kernel || kernel.Nodes.FirstOrDefault(node => node.Id == nodeId) is not { } node || GpuAttributeConversion.Offered(kernel, node) is not { } toAttribute) return;
        try
        {
            var edits = toAttribute ? GpuAttributeConversion.ToAttribute(State, kernel, node) : ToVariable();
            Edit(edits[0], edits[1..]);
        }
        catch (LiberaFx.Models.Graph.ParticleAttributeConversion.RefusedException refused)
        {
            throw new InvalidOperationException(LiberaFx.Services.Settings.LocalizationService.Shared.Get(refused.Key, refused.Values), refused);
        }

        GpuEdit[] ToVariable()
        {
            var root = Graph.CreateSnapshot();
            return GpuAttributeConversion.ToVariable(root, Find(root)!, State, kernel, node.Attribute!);
        }
        LiberaFx.Models.Graph.GraphNodeSnapshot? Find(LiberaFx.Models.Graph.GraphSnapshot graph) => graph.Nodes.FirstOrDefault(item => item.Id == ContainerId) ??
            graph.Nodes.Select(item => item.ChildGraph is { } child ? Find(child) : null).FirstOrDefault(found => found is not null);
    }
    public string Text
    {
        get
        {
            if (_text is not null) return _text;
            if (Kernel is not { } k) return "";
            if (State.Drafts.TryGetValue(k.Id, out var draft)) return _text = draft.Text;
            if (IsTextReadOnly) k = ExpandedState.Program.Kernels.Single(kernel => kernel.Id == k.Id);
            try { return _text = GpuDsl.Emit(k, resources: GpuFieldSlots.Resources(State.Program)).Text; }
            catch (GpuValidationException) { return ""; }
        }
    }
    public GpuNode Add(GpuOp op, GpuType type, GpuPosition? position = null)
    {
        if (Kernel is not { } k) throw new InvalidOperationException("Open a kernel.");
        var components = type switch { GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4, _ => 1 };
        var descriptors = GpuOperationRegistry.GetDefaultInputs(op, type);
        if (GpuOperationRegistry.Find(op) is { Grows: true } growing) descriptors = descriptors.Take(growing.MinInputs).ToArray();
        if (op == GpuOp.Compose) descriptors = descriptors.Take(Math.Max(2, components)).ToArray();
        if (GpuOperationRegistry.TryInferType(op, descriptors.Select(d => d.DefaultType).ToArray(), out var inferred))
            type = inferred;
        if (op is GpuOp.SampleField or GpuOp.FieldInside)
        {
            // A sampled field's type follows its declaration; the inside flag is always Bool.
            var field = State.Program.Fields?.FirstOrDefault()
                ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Field.AddFirst"));
            type = op == GpuOp.FieldInside ? GpuType.Bool : GpuFieldSlots.ValueType(field);
        }
        // W6-1: a Field of the effect's World Field graph; it starts on the first Field's influence.
        var worldField = op == GpuOp.WorldField
            ? Graph.ReadableFieldNames(ContainerId).FirstOrDefault() ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Field.WorldAddFirst"))
            : null;
        if (worldField is not null) type = GpuType.Float;
        // W7c: Collide reads a Scene Depth Field; it starts on the corrected position.
        var sceneDepth = op == GpuOp.SceneCollide
            ? Graph.SceneDepthNames().FirstOrDefault() ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Field.SceneDepthAddFirst"))
            : null;
        if (sceneDepth is not null || op == GpuOp.CollideShape) type = GpuType.Float3;
        // Point Sets: Sample and Info start on the Attribute Graph's first Point Set (surface, triangles);
        // Read Point Attributes starts on Position.
        var pointSet = op is GpuOp.PointSetSample or GpuOp.PointSetCount
            ? Graph.PointSetNames().FirstOrDefault() ?? throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.AddFirst"))
            : null;
        if (op == GpuOp.PointSetRead) type = GpuType.Float3;
        // #182 Decompose Transform starts on Position (output 0).
        if (op == GpuOp.DecomposeTransform) type = GpuType.Float3;
        if (op == GpuOp.ReadAttributeById)
        {
            var targetAttr = State.Program.Attributes.FirstOrDefault(a => a.Type == type)
                ?? State.Program.Attributes.First(a => a.Id == "Position");
            type = targetAttr.Type;
        }
        var n = new GpuNode
        {
            Id = "n_" + Guid.NewGuid().ToString("N"), Op = op, Type = type,
            // Scalability (#109) starts on the CPU node's defaults: Low 0.25, Medium 0.5, High/Ultra/Cinematic 1.
            Value = op == GpuOp.Constant ? Enumerable.Repeat(0d, components).ToList() : op == GpuOp.Scalability ? [0.25, 0.5, 1, 1, 1] :
                // #167 Collide Shape starts as a ground plane, on the corrected position.
                op == GpuOp.CollideShape ? [GpuCollideLowering.Plane, 0] : [],
            Attribute = op == GpuOp.ReadAttribute ? ParticleAbi.Attributes.First(a => a.Type == type).Id :
                op == GpuOp.ReadAttributeById ? (State.Program.Attributes.FirstOrDefault(a => a.Type == type)?.Id ?? "Position") : null,
            Uniform = op == GpuOp.ReadUniform ? ParticleAbi.Uniforms.First(u => u.Value == type).Key : null,
            ComponentIndex = op is GpuOp.Component or GpuOp.WorldField or GpuOp.SceneCollide or GpuOp.CollideShape or GpuOp.PointSetRead or GpuOp.DecomposeTransform ? 0 :
                op is GpuOp.PointSetSample or GpuOp.PointSetCount ? 1 : null,
            Resource = op == GpuOp.SampleFlowMap
                ? State.Program.Resources.FirstOrDefault(resource => resource.Kind == ResourceKind.FlowMap2D)?.Id
                : op is GpuOp.SampleField or GpuOp.FieldInside ? State.Program.Fields![0].Name : worldField ?? sceneDepth ?? pointSet,
            Curve = op == GpuOp.FCurve ? GpuCurveData.DefaultLinear() : null,
            Inputs = descriptors.Select(_ => "").ToList()
        };
        n = GpuVariableEdits.Fill(n, k);
        position ??= new(350, k.Nodes.Where(node => GpuGraphLayout.IsDrawn(node)).Select(node => GetPosition(node).Y + GpuGraphLayout.NodeHeight(node))
            .DefaultIfEmpty(0).Max() + 60);
        // Particle Goal (#99): Spring and Arrive start wired to the particle's own values, so they work as placed.
        var helpers = GoalInputs(n, position);
        if (helpers.Count > 0) n = n with { Inputs = n.Inputs.Select((input, index) => helpers.TryGetValue(index, out var helper) ? helper.Node.Id : input).ToList() };
        var edits = helpers.Values.SelectMany(helper => new[]
        {
            new GpuEdit { Action = "add", KernelId = k.Id, Node = helper.Node },
            new GpuEdit { Action = "move", KernelId = k.Id, NodeId = helper.Node.Id, Position = helper.Position }
        }).Concat([
            new GpuEdit { Action = "add", KernelId = k.Id, Node = n },
            new GpuEdit { Action = "move", KernelId = k.Id, NodeId = n.Id, Position = position }]).ToArray();
        Edit(edits[0], edits[1..]);
        return n;
    }
    // Spring reads Position and Velocity and pulls toward Home (else Target) when declared; Arrive goes from Home
    // to Target over the particle's Age. Inputs left unconnected keep their inline defaults.
    private Dictionary<int, (GpuNode Node, GpuPosition Position)> GoalInputs(GpuNode node, GpuPosition at)
    {
        var result = new Dictionary<int, (GpuNode, GpuPosition)>();
        if (!GpuGoalLowering.IsGoalOp(node.Op)) return result;
        string? Declared(params string[] names) => names.FirstOrDefault(name =>
            State.Program.Attributes.Any(attribute => attribute.Id == name && attribute.Type == GpuType.Float3));
        string? DeclaredColor(string name) =>
            State.Program.Attributes.Any(attribute => attribute.Id == name && attribute.Type == GpuType.Float4) ? name : null;
        void Read(int input, string? attribute, GpuType type)
        {
            if (attribute is null) return;
            result[input] = (new GpuNode { Id = "n_" + Guid.NewGuid().ToString("N"), Op = GpuOp.ReadAttribute, Type = type, Attribute = attribute },
                new(Math.Max(0, at.X - 220), at.Y + result.Count * 70));
        }
        switch (node.Op)
        {
            case GpuOp.Spring:
                Read(0, "Position", GpuType.Float3);
                Read(1, "Velocity", GpuType.Float3);
                Read(2, Declared(GpuGoalLowering.HomeAttribute, GpuGoalLowering.TargetAttribute), GpuType.Float3);
                break;
            case GpuOp.Arrive:
                Read(0, Declared(GpuGoalLowering.HomeAttribute), GpuType.Float3);
                Read(1, Declared(GpuGoalLowering.TargetAttribute), GpuType.Float3);
                Read(2, "Age", GpuType.Float);
                break;
            case GpuOp.ArriveProgress:
                Read(0, "Age", GpuType.Float);
                break;
            case GpuOp.ArriveColor:
                // #102: from the colour at birth to the stored target colour.
                Read(0, DeclaredColor(GpuGoalLowering.SourceColorAttribute), GpuType.Float4);
                Read(1, DeclaredColor(GpuGoalLowering.TargetColorAttribute), GpuType.Float4);
                Read(2, "Age", GpuType.Float);
                break;
        }
        return result;
    }
    public GpuPosition GetPosition(GpuNode node)
    {
        if (Kernel is not { } kernel) throw new InvalidOperationException("Open a kernel.");
        var id = node.Op == GpuOp.GroupOutput && kernel.Nodes.Any(card => card.Id == node.Inputs[0]) ? node.Inputs[0] : node.Id; // a pin is where its card is
        var key = GpuParticleEditorService.Key(kernel.Id, id);
        if (State.Positions.TryGetValue(key, out var saved)) return saved;
        return (_defaultPositions ??= GpuGraphLayout.CreatePositions(kernel))[key];
    }
    public void ArrangeNodes()
    {
        if (Kernel is not { } kernel) throw new InvalidOperationException("Open a kernel.");
        var positions = GpuGraphLayout.CreatePositions(kernel);
        var edits = kernel.Nodes.Where(node => GpuGraphLayout.IsDrawn(node) && GetPosition(node) != positions[GpuParticleEditorService.Key(kernel.Id, node.Id)])
            .Select(node => new GpuEdit { Action = "move", KernelId = kernel.Id, NodeId = node.Id,
                Position = positions[GpuParticleEditorService.Key(kernel.Id, node.Id)] }).ToArray();
        if (edits.Length > 0) Edit(edits[0], edits.Skip(1).ToArray());
    }
    private const string ClipboardPrefix = "LIBERA-FX-GPU-GRAPH-1\n";
    private sealed record ClipboardNode(GpuNode Node, GpuPosition Position, GraphNodeSnapshot? Group = null);
    public string CopyNodes(IEnumerable<string> selection)
    {
        if (Kernel is not { } kernel) throw new InvalidOperationException("Open a kernel.");
        var ids = selection.ToHashSet();
        ids.UnionWith(kernel.Nodes.Where(n => n.Op == GpuOp.GroupOutput && ids.Contains(n.Inputs[0])).Select(n => n.Id).ToArray());
        var nodes = kernel.Nodes.Where(n => ids.Contains(n.Id)).Select(n => new ClipboardNode(
            n with { Inputs = n.Inputs.Select(input => ids.Contains(input) ? input : "").ToList(), SourceSpan = null },
            GetPosition(n), GpuKernelGroups.Find(ParticleGraph, n))).ToArray();
        var text = ClipboardPrefix + JsonSerializer.Serialize(nodes);
        if (nodes.Length == 0 || text.Length > 1_000_000) throw new ArgumentException("GPU clipboard selection is empty or too large.");
        return text;
    }
    public IReadOnlyList<string> PasteNodes(string text, GpuPosition position)
    {
        if (Kernel is not { } kernel) throw new InvalidOperationException("Open a kernel.");
        if (text.Length > 1_000_000 || !text.StartsWith(ClipboardPrefix, StringComparison.Ordinal))
            throw new ArgumentException("Clipboard does not contain GPU graph nodes.");
        var nodes = JsonSerializer.Deserialize<ClipboardNode[]>(text[ClipboardPrefix.Length..]);
        if (nodes is null || nodes.Length is 0 or > 4096 || nodes.Any(n => n is null || n.Node is null ||
            n.Position is null || !double.IsFinite(n.Position.X) || !double.IsFinite(n.Position.Y) ||
            string.IsNullOrEmpty(n.Node.Id) || n.Node.Inputs is null ||
            !Enum.IsDefined(n.Node.Op) && !GpuOperatorNames.IsFromPack(n.Node.Op) || !Enum.IsDefined(n.Node.Type)))
            throw new ArgumentException("Invalid GPU clipboard nodes.");
        if (nodes.Select(n => n.Node.Id).Distinct().Count() != nodes.Length)
            throw new ArgumentException("Duplicate GPU clipboard node IDs.");
        var ids = nodes.ToDictionary(n => n.Node.Id, _ => "n_" + Guid.NewGuid().ToString("N"));
        var left = nodes.Min(n => n.Position.X); var top = nodes.Min(n => n.Position.Y);
        var edits = new List<GpuEdit>();
        var wires = PasteGroups(kernel.Id, nodes.Where(n => n.Group is not null).Select(n => (n.Node, n.Group!, new GpuPosition(position.X + n.Position.X - left, position.Y + n.Position.Y - top))).ToArray(),
            nodes.Where(n => n.Node.Op == GpuOp.GroupOutput).Select(n => n.Node).ToArray(), ids, edits);
        foreach (var source in nodes)
        {
            if (GpuGroupCards.Is(source.Node.Op)) continue;
            var node = source.Node with { Id = ids[source.Node.Id],
                Inputs = source.Node.Inputs.Select(input => ids.GetValueOrDefault(input) ?? "").ToList(), SourceSpan = null };
            edits.Add(new() { Action = "add", KernelId = kernel.Id, Node = node });
            edits.Add(new() { Action = "move", KernelId = kernel.Id, NodeId = node.Id,
                Position = new(position.X + source.Position.X - left, position.Y + source.Position.Y - top) });
        }
        edits.AddRange(wires);
        if (edits.Count == 0) throw new ArgumentException("Invalid GPU clipboard nodes.");
        Edit(edits[0], edits.Skip(1).ToArray());
        return nodes.Where(n => n.Node.Op != GpuOp.GroupOutput).Select(n => ids[n.Node.Id]).ToArray();
    }
    /// <summary>Adds a flow step and returns its id.</summary>
    public string AddFlow(FlowKind kind, GpuSpriteRenderer? spriteRenderer = null)
    {
        var kernel = kind is FlowKind.Spawn or FlowKind.Update
            ? State.Program.Kernels.FirstOrDefault(k => k.Stage.ToString() == kind.ToString()) : null;
        var id = "pass_" + Guid.NewGuid().ToString("N");
        Edit(new()
        {
            Action = "flow-add",
            // Render steps have no texture of their own: textures come only through the material.
            Flow = new() { Id = id, Kind = kind, Kernel = kernel?.Id },
            SpriteRenderer = spriteRenderer
        });
        return id;
    }
    public bool TryCompile(out CompiledGpuProgram? compiled)
    {
        if (TopologyErrorMessage is { } topologyError)
        {
            _statusIsTopologyError = true;
            compiled = null; Status = topologyError;
            StatusChanged?.Invoke(this, EventArgs.Empty); return false;
        }
        try
        {
            _statusIsTopologyError = false;
            var emission = Graph.Nodes.FirstOrDefault(n => n.Id == ContainerId)?.ChildGraph;
            compiled = GpuParticleEditorService.Compile(GpuParticleEditorService.WithEmissionDefaults(GpuKernelGroups.Expand(State, emission), emission));
            Status = LocalizationService.Shared.Get("Gpu.Status.Compiled");
            StatusChanged?.Invoke(this, EventArgs.Empty);
            return true;
        }
        catch (GpuValidationException e)
        {
            compiled = null; Status = string.Join("\n", e.Diagnostics.Select(d => d.Code + ": " + d.Message));
            StatusChanged?.Invoke(this, EventArgs.Empty); return false;
        }
    }
    public GpuTopologyStatus TopologyStatus
    {
        get
        {
            var node = Graph.Nodes.FirstOrDefault(item => item.Id == ContainerId);
            return node is null ? GpuTopologyStatus.ContainerMissing :
                ParticleTopology.Read(node.Parameters) is not null ? GpuTopologyStatus.DraftUnsupported : GpuTopologyStatus.Ready;
        }
    }
    public bool CanRemoveTopologyDraft
    {
        get
        {
            var node = Graph.Nodes.FirstOrDefault(item => item.Id == ContainerId);
            return !ParticleAuthoringCapabilities.TrailChainAvailable && node is not null &&
                !Graph.IsReadOnly && !node.IsLocked && !node.IsParameterLocked(ParticleTopology.ParameterId) &&
                ParticleTopology.Read(node.Parameters) is not null;
        }
    }
    public string? TopologyErrorMessage => TopologyStatus switch
    {
        GpuTopologyStatus.ContainerMissing => LocalizationService.Shared.Get("Particle.TopologyEditUnavailable"),
        GpuTopologyStatus.DraftUnsupported => LocalizationService.Shared.Get("Particle.TopologyCompileUnsupported"),
        _ => null
    };
    public bool ValidateSources()
    {
        if (TopologyErrorMessage is { } topologyError)
        {
            _statusIsTopologyError = true;
            Status = topologyError;
            StatusChanged?.Invoke(this, EventArgs.Empty);
            return false;
        }
        if (!State.IsFluid)
        {
            return TryCompile(out _);
        }
        _statusIsTopologyError = false;
        var errors = Diagnostics;
        Status = errors.Count == 0 ? LocalizationService.Shared.Get("Fluid.Validated")
            : string.Join("\n", errors.Select(error => error.Message));
        StatusChanged?.Invoke(this, EventArgs.Empty);
        return errors.Count == 0;
    }
    public void Dispose()
    {
        Graph.History.StateChanged -= OnHistoryChanged;
        Graph.PropertyChanged -= OnGraphChanged;
        if (Graph.NodeDefinitions is { } definitions) definitions.PacksChanged -= OnNodePacksChanged;
    }
}
