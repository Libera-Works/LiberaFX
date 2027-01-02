using System.Text.Json.Serialization.Metadata;
using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Services.Gpu;

using LiberaFx.Converter.Language;

namespace LiberaFx.Models.Graph;

[JsonConverter(typeof(GraphNodeKindConverter))]
public readonly record struct GraphNodeKind(string Value)
{
    public static GraphNodeKind Float => new("Float");
    public static GraphNodeKind FloatX2 => new("FloatX2");
    public static GraphNodeKind FloatX3 => new("FloatX3");
    public static GraphNodeKind FloatX4 => new("FloatX4");
    public static GraphNodeKind Int32 => new("Int32");
    public static GraphNodeKind Signal => new("Signal");
    public static GraphNodeKind Sequence => new("Sequence");
    public static GraphNodeKind InputProperty => new("InputProperty");
    public static GraphNodeKind InputSignal => new("InputSignal");
    public static GraphNodeKind OutputProperty => new("OutputProperty");
    public static GraphNodeKind OutputSignal => new("OutputSignal");
    public static GraphNodeKind FloatFCurve => new("FloatFCurve");
    public static GraphNodeKind GraphGroup => new("GraphGroup");
    public static GraphNodeKind SpawnableGroup => new("SpawnableGroup");
    public static GraphNodeKind Comment => new("Comment");
    public static GraphNodeKind Time => new("Time");
    public static GraphNodeKind Add => new("Add");
    public static GraphNodeKind Subtract => new("Subtract");
    public static GraphNodeKind Multiply => new("Multiply");
    public static GraphNodeKind Divide => new("Divide");
    public static GraphNodeKind AddVector2 => new("AddVector2");
    public static GraphNodeKind SubtractVector2 => new("SubtractVector2");
    public static GraphNodeKind MultiplyVector2 => new("MultiplyVector2");
    public static GraphNodeKind DivideVector2 => new("DivideVector2");
    public static GraphNodeKind AddVector3 => new("AddVector3");
    public static GraphNodeKind SubtractVector3 => new("SubtractVector3");
    public static GraphNodeKind MultiplyVector3 => new("MultiplyVector3");
    public static GraphNodeKind DivideVector3 => new("DivideVector3");
    public static GraphNodeKind AddVector4 => new("AddVector4");
    public static GraphNodeKind SubtractVector4 => new("SubtractVector4");
    public static GraphNodeKind MultiplyVector4 => new("MultiplyVector4");
    public static GraphNodeKind DivideVector4 => new("DivideVector4");
    public static GraphNodeKind ScalarToVector2 => new("ScalarToVector2");
    public static GraphNodeKind ScalarToVector3 => new("ScalarToVector3");
    public static GraphNodeKind ScalarToVector4 => new("ScalarToVector4");
    public static GraphNodeKind BreakVector2 => new("BreakVector2");
    public static GraphNodeKind BreakVector3 => new("BreakVector3");
    public static GraphNodeKind BreakVector4 => new("BreakVector4");
    public static GraphNodeKind Vector2ToVector3 => new("Vector2ToVector3");
    public static GraphNodeKind Vector2ToVector4 => new("Vector2ToVector4");
    public static GraphNodeKind Vector3ToVector2 => new("Vector3ToVector2");
    public static GraphNodeKind Vector3ToVector4 => new("Vector3ToVector4");
    public static GraphNodeKind Vector4ToVector2 => new("Vector4ToVector2");
    public static GraphNodeKind Vector4ToVector3 => new("Vector4ToVector3");
    public static GraphNodeKind MaskVector2 => new("MaskVector2");
    public static GraphNodeKind MaskVector3 => new("MaskVector3");
    public static GraphNodeKind MaskVector4 => new("MaskVector4");
    public static GraphNodeKind ColorToVector4 => new("ColorToVector4");
    public static GraphNodeKind Vector4ToColor => new("Vector4ToColor");
    public override string ToString() => Value ?? string.Empty;
}

public sealed class GraphNodeKindConverter : JsonConverter<GraphNodeKind>
{
    public override GraphNodeKind Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
    {
        if (reader.TokenType == JsonTokenType.String && reader.GetString() is { } value)
            return new GraphNodeKind(Guid.TryParse(value, out var id) ? id.ToString("D") : value);
        throw new JsonException("Invalid graph node type.");
    }

    public override void Write(Utf8JsonWriter writer, GraphNodeKind value, JsonSerializerOptions options) =>
        writer.WriteStringValue(value.Value);
}

public enum GraphPortCategory
{
    Parameter,
    Signal
}

public sealed record GraphRuntimeDefinition(string Kind, int AbiVersion, string Execution);

public sealed partial record GraphNodeDefinition(
    GraphNodeKind Kind,
    Guid TypeId,
    string Namespace,
    string Name,
    string PortType,
    GraphPortCategory PortCategory,
    string Group)
{
    private static readonly JsonSerializerOptions SerializerOptions = new() { PropertyNameCaseInsensitive = true, UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow };
    /// <summary>The definitions of one state of the registry, by their kinds and by all words that <see cref="TryFind"/> knows them by.</summary>
    private sealed class DefinitionIndex
    {
        public readonly IReadOnlyList<GraphNodeDefinition> Of;
        public readonly Dictionary<GraphNodeKind, GraphNodeDefinition> ByKind;
        private readonly Lazy<(Dictionary<string, GraphNodeDefinition> Words, Dictionary<string, GraphNodeDefinition?> Names)> _words;

        public DefinitionIndex(IReadOnlyList<GraphNodeDefinition> of)
        {
            (Of, ByKind) = (of, of.ToDictionary(d => d.Kind));
            _words = new(() =>
            {
                var words = new Dictionary<string, GraphNodeDefinition>(StringComparer.OrdinalIgnoreCase);
                var names = new Dictionary<string, GraphNodeDefinition?>(StringComparer.OrdinalIgnoreCase);
                foreach (var item in Of)
                {
                    if (item.Kind.Value is { } kind) words.TryAdd(kind, item);
                    words.TryAdd(item.QualifiedName, item);
                    words.TryAdd(item.TypeId.ToString("D"), item);
                    if (!names.TryAdd(item.Name, item)) names[item.Name] = null; // two have it, so it names none
                }
                return (words, names);
            });
        }

        public GraphNodeDefinition? Find(string word) => _words.Value.Words.GetValueOrDefault(word) ?? _words.Value.Names.GetValueOrDefault(word);
    }

    private static DefinitionIndex? _index;
    private static DefinitionIndex Index
    {
        get
        {
            var all = All;
            if (Volatile.Read(ref _index) is { } index && ReferenceEquals(index.Of, all)) return index;
            index = new(all);
            Volatile.Write(ref _index, index);
            return index;
        }
    }
    public static IReadOnlyDictionary<GraphNodeKind, GraphNodeDefinition> ByKind => Index.ByKind;
    public static GraphNodeDefinition? Find(GraphNodeKind kind) => Index.ByKind.GetValueOrDefault(kind);
    private static readonly List<string> Warnings = [];
    private static readonly object RegistryLock = new();
    private static IReadOnlyList<GraphNodeDefinition> _all = LoadAll();
    public static IReadOnlyList<GraphNodeDefinition> All => Volatile.Read(ref _all);
    public static IReadOnlyList<GraphNodeDefinition> Core { get; } = _all;
    public static IReadOnlyList<GraphNodeDefinition> AuthoringCore { get; } =
        Array.AsReadOnly(Core.Where(item => !item.IsInternalRuntime &&
            (ParticlePathPositionAvailable || item.TypeName != "CpuParticlePathPosition")).ToArray());
    // Particle Path Position is shown as experimental (Update stage only,
    // Break segments). Its runtime behavior is not yet verified by execution.
    public static bool ParticlePathPositionAvailable => true;
    public static IReadOnlyList<string> LoadWarnings => Warnings;
    public string QualifiedName => $"{Namespace}.{TypeName}";
    public string TypeName { get; init; } = string.Empty;
    /// <summary>Only the converter makes it, and no list offers it (node JSON "internal").</summary>
    public bool IsInternalRuntime { get; init; }
    /// <summary>Lists for choosing a node have it (node JSON "listed"; false: another card takes its place).</summary>
    public bool IsListed { get; init; } = true;
    /// <summary>What the node is for the rest of the program, in words of its file (NodeRoles).</summary>
    public NodeRoles Roles { get; init; } = NodeRoles.None;
    public string? DisplayNameKey { get; init; }
    /// <summary>#117: the definition file a project node type was loaded from (not part of the definition itself).</summary>
    [System.Text.Json.Serialization.JsonIgnore]
    public string? SourceFile { get; init; }
    /// <summary>#411: the node pack whose file this definition was made from (PackNodes.Load); null for one that somebody wrote.</summary>
    [System.Text.Json.Serialization.JsonIgnore]
    public string? NodePack { get; init; }
    public string? DescriptionKey { get; init; }
    public string? GroupNameKey { get; init; }
    /// <summary>#230: other words the node menu finds this node by (node JSON "keywords"), e.g. "Make Transform", "TRS".</summary>
    public IReadOnlyList<string> Keywords { get; init; } = [];
    /// <summary>#395: the name of the node's call in the effect language (node JSON "call", e.g. particle.write); null: made from its kind (EffectCalls).</summary>
    public string? Call { get; init; }
    public string? RendererTarget { get; init; }
    /// <summary>#302: the name a project's own drawing code registers for this card (node JSON "renderer", ProjectRenderers). Null: not such a card.</summary>
    public string? Renderer { get; init; }
    /// <summary>
    /// #114: the operator an image node runs for each pixel, by its full name (node JSON "pixelOperator", e.g.
    /// libera.nodes.image/Ring; ProceduralPixelGraph.Operator). Null: not an image node.
    /// </summary>
    public string? PixelOperator { get; init; }
    /// <summary>The step this geometry node makes in its Procedural Model's plan (#192).</summary>
    public string? GeometryOperator { get; init; }
    /// <summary>
    /// #114: in an owner with a card graph (CardGraph) this node is a small calculation, not a card of its own: the stack
    /// draws connected calculations as one chip (node JSON "calculation").
    /// </summary>
    public bool IsCalculation { get; init; }
    /// <summary>#121: where the node is usable (node JSON "places", node-availability.md). Default: the default places.</summary>
    public NodePlaces Places { get; init; } = NodePlaces.Default;
    /// <summary>#391: the features a renderer must have to draw this node (node JSON "needs", EngineFeatures). What depends on wiring is not here.</summary>
    public IReadOnlyList<string> Needs { get; init; } = [];
    /// <summary>Graph layers some place of this node belongs to (world-layers.md §6.2): effect, field, topology, attribute.</summary>
    public IReadOnlyList<string> Layers => Places.Layers;
    public bool IsCpuRenderer => RendererTarget is "Cpu" or "Both";
    public bool IsGpuRenderer => RendererTarget is "Gpu" or "Both";
    public bool IsParticleRenderer => IsCpuRenderer || IsGpuRenderer;
    /// <summary>Mandatory Render Graph contract of every particle renderer.</summary>
    public RenderGraphContract? RenderGraph { get; init; }
    /// <summary>
    /// How a renderer appears as a card in each place it can be added (RendererCardContext): its name
    /// and translation key. A renderer is offered in a Direct Draw only when it declares a directDraw card.
    /// </summary>
    public IReadOnlyDictionary<string, RendererCard> RendererCards { get; init; } = new Dictionary<string, RendererCard>();
    public RendererCard? Card(string context) => RendererCards.GetValueOrDefault(context);
    public IReadOnlyList<NodeParameterDefinition> Parameters { get; init; } = [];
    public IReadOnlyList<GraphInputPortDefinition>? InputPorts { get; init; }
    public IReadOnlyList<GraphOutputPortDefinition>? OutputPorts { get; init; }
    public IReadOnlyList<DynamicPinGroupDefinition>? DynamicPins { get; init; }
    public GraphRuntimeDefinition? Runtime { get; init; }
    public IReadOnlyList<GraphConversionDefinition> Conversions { get; init; } = [];
    public string KindDomain => Services.Gpu.GpuParticleEditorService.IsGpu(Kind) ? "GpuParticle" : "Cpu";

    /// <summary>
    /// The inputs in the order of their slots in a package and in a parameter change. It is the declared order, but not in Transform: its Parent
    /// went to the top of the card (#599), and a package keeps the slots it had.
    /// </summary>
    internal IEnumerable<GraphInputPortDefinition> SlotInputs => Kind.Value == "Transform" ? (InputPorts ?? []).OrderBy(port => port.Id == "parent") : InputPorts ?? [];

    public GraphPortCategory GetInputPortCategory(string? portId) =>
        InputPorts?.FirstOrDefault(port => port.Id == portId)?.Category ?? PortCategory;

    public GraphPortCategory GetOutputPortCategory(string? portId) =>
        OutputPorts?.FirstOrDefault(port => port.Id == portId)?.Category ?? PortCategory;

    public bool IsAdvancedInput(string? portId) =>
        InputPorts?.FirstOrDefault(port => port.Id == portId)?.Advanced == true ||
        (portId is null && InputPorts is null && Parameters.Count == 1
            ? Parameters[0].Advanced
            : Parameters.Any(parameter => parameter.Id == portId && parameter.Advanced));

    public bool IsAdvancedOutput(string? portId) =>
        OutputPorts?.FirstOrDefault(port => port.Id == portId)?.Advanced == true;

    public string? GetInputPortType(string? portId)
    {
        if (InputPorts is null) return portId is null ? PortType : null;
        var port = InputPorts.FirstOrDefault(port => port.Id == portId);
        return port is null ? null : port.PortType ?? PortType;
    }

    public string? GetOutputPortType(string? portId)
    {
        if (portId is null && Kind.Value == "InstanceAge") portId = "value";
        if (OutputPorts is null) return portId is null ? PortType : null;
        var port = OutputPorts.FirstOrDefault(port => port.Id == portId);
        return port?.PortType ?? (port is null ? null : PortType);
    }

    public static bool TryFind(string? value, out GraphNodeDefinition? definition,
        IEnumerable<GraphNodeDefinition>? available = null)
    {
        if (available is null)
        {
            definition = value is null ? null : Index.Find(value);
            return definition is not null;
        }
        definition = available.FirstOrDefault(item =>
            string.Equals(item.Kind.Value, value, StringComparison.OrdinalIgnoreCase) ||
            string.Equals(item.QualifiedName, value, StringComparison.OrdinalIgnoreCase) ||
            string.Equals(item.TypeId.ToString("D"), value, StringComparison.OrdinalIgnoreCase));
        if (definition is null)
        {
            var matches = available.Where(item => string.Equals(item.Name, value, StringComparison.OrdinalIgnoreCase)).Take(2).ToArray();
            if (matches.Length == 1) definition = matches[0];
        }
        return definition is not null;
    }

    public static IReadOnlyList<GraphNodeDefinition> LoadDirectory(string directory, out IReadOnlyList<string> warnings)
    {
        var loaded = new List<GraphNodeDefinition>();
        var errors = new List<string>();
        var ids = new HashSet<Guid>();
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var found = new List<GraphNodeDefinition>();
        foreach (var path in Directory.EnumerateFiles(directory, "*.json").OrderBy(path => path, StringComparer.Ordinal))
        {
            try
            {
                var parsed = new List<GraphNodeDefinition>();
                using var stream = File.OpenRead(path);
                AddDefinition(ReadFile(stream), parsed, ids, names);
                found.Add(parsed.Single() with { SourceFile = path });
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
            {
                errors.Add($"{Path.GetFileName(path)}: {ex.Message}");
            }
        }
        var renderers = found.Where(item => item.Renderer is not null).ToLookup(item => item.Renderer, StringComparer.Ordinal);
        foreach (var definition in found)
        {
            var path = definition.SourceFile!;
            try
            {
                // #302: the drawing code registers one of them, and nobody could say which.
                if (definition.Renderer is { } renderer && renderers[renderer].FirstOrDefault(item => item != definition) is { } twin)
                    throw new InvalidDataException($"The renderer '{renderer}' is also in {Path.GetFileName(twin.SourceFile)}. Each definition needs a name of its own.");
                loaded.Add(RegisterProject(definition));
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
            {
                errors.Add($"{Path.GetFileName(path)}: {ex.Message}");
            }
        }
        warnings = errors.AsReadOnly();
        return loaded.AsReadOnly();
    }

    /// <summary>Adds a definition of the project, or gives the same one that is there already. Throws InvalidDataException for another one of its id or name.</summary>
    internal static GraphNodeDefinition RegisterProject(GraphNodeDefinition definition)
    {
        lock (RegistryLock)
        {
            if (Core.Any(item => item.TypeId == definition.TypeId ||
                string.Equals(item.QualifiedName, definition.QualifiedName, StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException("Project definitions cannot replace Core node types.");
            var existing = _all.FirstOrDefault(item => item.TypeId == definition.TypeId ||
                string.Equals(item.QualifiedName, definition.QualifiedName, StringComparison.OrdinalIgnoreCase));
            if (existing is not null)
                return JsonSerializer.Serialize(existing, SerializerOptions) == JsonSerializer.Serialize(definition, SerializerOptions) ? existing
                    : throw new InvalidDataException(
                        "This UUID or qualified name has a different registered definition. Use a unique type UUID and qualified name, or restart after updating its definition.");
            // Keep registered types immutable so project switching cannot invalidate open graphs or history.
            Volatile.Write(ref _all, Array.AsReadOnly<GraphNodeDefinition>([.. _all, definition]));
            return definition;
        }
    }

    /// <summary>#117: adds an unknown-node placeholder (UnknownNodes); a kind that is already known is left alone.</summary>
    internal static void RegisterUnknown(GraphNodeDefinition definition)
    {
        lock (RegistryLock)
        {
            if (_all.Any(item => item.Kind == definition.Kind)) return;
            Volatile.Write(ref _all, Array.AsReadOnly<GraphNodeDefinition>([.. _all, definition]));
        }
    }

    public static string DisplayPortType(string portType) => portType switch
    {
        "Float" => "Scalar",
        "FloatX2" => "Vector2",
        "FloatX3" => "Vector3",
        "FloatX4" => "Vector4",
        "Int32" => "Int",
        _ when GraphEnumDefinition.TryGetTypeId(portType, out var id) &&
               GraphEnumDefinition.All.TryGetValue(id, out var definition) => definition.Name,
        _ => portType
    };

    /// <summary>
    /// The standard nodes are the files that this library holds a copy of: a new file is a new node, and no list names it. The file beside the
    /// program comes first, the copy when that one is missing or damaged. "order" gives a node its place in the lists; without it, it stands
    /// behind the others, by name.
    /// </summary>
    private static IReadOnlyList<GraphNodeDefinition> LoadAll()
    {
        var directory = Path.Combine(AppContext.BaseDirectory, "Assets", "Nodes");
        var standard = BuiltInAssets.Names("Nodes").ToHashSet(StringComparer.OrdinalIgnoreCase);
        var files = new List<(string Name, NodeFile Node, bool IsCopy)>();
        foreach (var name in standard)
        {
            try
            {
                files.Add((name, ReadStandard(Path.Combine(directory, name + ".json"), name), false));
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
            {
                files.Add((name, Copy(name, ex), true));
            }
        }
        var found = new List<GraphNodeDefinition>();
        var places = new List<(GraphNodeDefinition Definition, int Order, string Name)>();
        var ids = new HashSet<Guid>();
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        // A node that takes its names from another one comes after it.
        foreach (var file in files.OrderBy(file => file.Node.SharedNode is not null).ThenBy(file => file.Name, StringComparer.Ordinal))
        {
            try
            {
                AddStandard(file.Node);
            }
            catch (InvalidDataException ex) when (!file.IsCopy)
            {
                Named(file.Name, () => AddStandard(Copy(file.Name, ex)));
            }
            places.Add((found[^1], file.Node.Order ?? int.MaxValue, file.Name));
        }
        if (Directory.Exists(directory))
        {
            foreach (var path in Directory.EnumerateFiles(directory, "*.json").OrderBy(path => path, StringComparer.Ordinal))
            {
                var name = Path.GetFileNameWithoutExtension(path);
                if (standard.Contains(name) || name.Equals("nodes", StringComparison.OrdinalIgnoreCase)) continue;
                try
                {
                    using var stream = File.OpenRead(path);
                    var node = ReadFile(stream);
                    AddDefinition(node, found, ids, names);
                    places.Add((found[^1], node.Order ?? int.MaxValue, name));
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
                {
                    Trace.TraceWarning("Ignoring invalid node definition {0}: {1}", path, ex.Message);
                    Warnings.Add($"{Path.GetFileName(path)}: {ex.Message}");
                }
            }
        }

        GraphNodeDefinition[] definitions = [.. places.OrderBy(item => item.Order).ThenBy(item => item.Name, StringComparer.Ordinal).Select(item => item.Definition),
            .. GraphEnumBranchSchema.NodeDefinitions];
        if (definitions.Select(item => item.TypeId).Distinct().Count() != definitions.Length ||
            definitions.Select(item => item.QualifiedName).Distinct(StringComparer.OrdinalIgnoreCase).Count() != definitions.Length)
            throw new InvalidDataException("Generated Enum node definitions conflict with the node catalog.");
        return Array.AsReadOnly(definitions);

        bool AddStandard(NodeFile node)
        {
            AddDefinition(node, found, ids, names, isStandard: true);
            return true;
        }

        static NodeFile Copy(string name, Exception ex)
        {
            Trace.TraceWarning("Using embedded node definition for {0}: {1}", name, ex.Message);
            Warnings.Add($"{name}.json: {ex.Message} (using built-in definition)");
            using var stream = BuiltInAssets.Open("Nodes", name);
            return Named(name, () => ReadFile(stream));
        }

        // The copy is the last one: what is wrong with it stops the program, and the message says which file it is.
        static T Named<T>(string name, Func<T> read)
        {
            try { return read(); }
            catch (Exception ex) when (ex is JsonException or InvalidDataException) { throw new InvalidDataException($"{name}.json: {ex.Message}", ex); }
        }
    }

    private static NodeFile ReadFile(Stream stream)
    {
        try
        {
            return JsonSerializer.Deserialize<NodeFile>(stream, SerializerOptions) ?? throw new InvalidDataException("Invalid node definition.");
        }
        catch (JsonException) when (stream.CanSeek)
        {
            stream.Position = 0;
            using var document = JsonDocument.Parse(stream);
            if (UnknownWord(document.RootElement, typeof(NodeFile), "") is { } unknown) throw new InvalidDataException(unknown);
            throw;
        }
    }

    /// <summary>The first word of a file that the loader does not know, where it stands, and the nearest one that it knows.</summary>
    private static string? UnknownWord(JsonElement value, Type type, string path)
    {
        var known = SerializerOptions.GetTypeInfo(type);
        if (known.Kind is JsonTypeInfoKind.Enumerable or JsonTypeInfoKind.Dictionary)
        {
            if (value.ValueKind == JsonValueKind.Array)
                return value.EnumerateArray().Select((item, index) => UnknownWord(item, known.ElementType!, $"{path}[{index}]")).FirstOrDefault(found => found is not null);
            return value.ValueKind == JsonValueKind.Object
                ? value.EnumerateObject().Select(item => UnknownWord(item.Value, known.ElementType!, $"{path}.{item.Name}")).FirstOrDefault(found => found is not null) : null;
        }
        if (known.Kind != JsonTypeInfoKind.Object || value.ValueKind != JsonValueKind.Object) return null;
        foreach (var item in value.EnumerateObject())
        {
            if (known.Properties.FirstOrDefault(property => property.Name.Equals(item.Name, StringComparison.OrdinalIgnoreCase)) is not { } property)
                return $"Unknown word '{item.Name}'{(path.Length > 0 ? $" in {path.TrimStart('.')}" : "")}." + NearNames.Hint(item.Name, known.Properties.Select(one => JsonNamingPolicy.CamelCase.ConvertName(one.Name)));
            if (UnknownWord(item.Value, property.PropertyType, $"{path}.{item.Name}") is { } inside) return inside;
        }
        return null;
    }

    /// <summary>The file of a standard node. It may be changed, but it stays the same node: saved graphs and packages hold its id.</summary>
    private static NodeFile ReadStandard(string path, string name)
    {
        var bytes = File.ReadAllBytes(path);
        using var file = new MemoryStream(bytes);
        var node = ReadFile(file);
        using var stream = BuiltInAssets.Open("Nodes", name);
        using var copy = new MemoryStream();
        stream.CopyTo(copy);
        if (bytes.AsSpan().SequenceEqual(copy.GetBuffer().AsSpan(0, (int)copy.Length))) return node;
        copy.Position = 0;
        var own = ReadFile(copy);
        if ((node.TypeId, node.Namespace, node.Kind) != (own.TypeId, own.Namespace, own.Kind)) throw new InvalidDataException("The file holds another node.");
        // What a standard node does is the same everywhere. A node of a project can do something else.
        return node.ResultLine == own.ResultLine && (node.Content ?? []).SequenceEqual(own.Content ?? []) ? node
            : throw new InvalidDataException("The \"content\" of a standard node cannot be changed. Write a node of the project.");
    }

    private static void AddDefinition(NodeFile node, List<GraphNodeDefinition> definitions, HashSet<Guid> ids, HashSet<string> names, bool isStandard = false)
    {
        if (node.SharedNode is { } shared) Share(node, definitions.Find(item => item.Namespace == "LiberaFx" && item.TypeName == shared) ??
            throw new InvalidDataException($"The shared node '{shared}' is not there."));
        var (content, any) = ReadContent(node);
        if (node.SchemaVersion != 1 || node.TypeId == Guid.Empty ||
            !IsIdentifier(node.Kind) || string.IsNullOrWhiteSpace(node.Namespace) ||
            !node.Namespace.Split('.').All(IsIdentifier) ||
            string.IsNullOrWhiteSpace(node.Name) || string.IsNullOrWhiteSpace(node.Group) ||
            string.IsNullOrWhiteSpace(node.PortType) ||
            !Enum.TryParse(node.PortCategory, out GraphPortCategory category) || !Enum.IsDefined(category))
            throw new InvalidDataException("Invalid node definition.");
        var qualifiedName = $"{node.Namespace}.{node.Kind}";
        if (ids.Contains(node.TypeId) || names.Contains(qualifiedName))
            throw new InvalidDataException("Duplicate node type UUID or qualified name.");
        if (!isStandard && (node.Internal || node.Sink)) throw new InvalidDataException("Only a standard node can be \"internal\" or a \"sink\".");
        if (node.Sink && node.OutputPorts is not { Count: 0 }) throw new InvalidDataException("A \"sink\" has the outputs [].");
        var parameters = new List<NodeParameterDefinition>();
        List<GraphInputPortDefinition>? inputs = null;
        if (node.InputPorts is not null)
        {
            inputs = [];
            var inputIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var port in node.InputPorts)
            {
                if (port is null || !IsIdentifier(port.Id) || !inputIds.Add(port.Id!) ||
                    string.IsNullOrWhiteSpace(port.Name) ||
                    (port.PortType is not null && (string.IsNullOrWhiteSpace(port.PortType) || port.PortType.Length > 128)) ||
                    inputs.Count >= 32)
                    throw new InvalidDataException("Invalid input port definition.");
                // The id is read too, so no two pins or values may share a word.
                if (port.Call is { } word)
                    if (!IsIdentifier(word) || node.InputPorts.Any(other => other != port && (other?.Id == word || other?.Call == word)) || node.Parameters?.Any(item => item?.Id == word) == true)
                        throw new InvalidDataException($"The name '{word}' of an input in the effect language belongs to another pin or value.");
                if (!TryPortCategory(port.Category, category, out var portCategory))
                    throw new InvalidDataException("Invalid input port category.");
                JsonElement? defaultValue = port.DefaultValue.ValueKind == JsonValueKind.Undefined
                    ? null : port.DefaultValue.Clone();
                var portType = port.PortType ?? node.PortType;
                if (node.Runtime is not null && portCategory == GraphPortCategory.Parameter &&
                    (portType is not ("Float" or "Bool" or "FloatX2" or "FloatX3" or "FloatX4" or "Color" or "Location") ||
                     portType == "Location" && defaultValue is not null ||
                     defaultValue is { } numericDefault && !NodeParameter.IsValidValue(
                         portType switch { "Float" => "float", "Bool" => "bool", "FloatX2" => "vector2", "FloatX3" => "vector3",
                             "FloatX4" or "Location" => "vector4", _ => "color" }, numericDefault)))
                    throw new InvalidDataException("Custom parameter input ports require a numeric type and valid default.");
                if (node.Runtime is not null && portCategory == GraphPortCategory.Signal && portType != "Signal")
                    throw new InvalidDataException("Signal input ports must use the Signal type.");
                inputs.Add(new GraphInputPortDefinition(port.Id!, port.Name, port.PortType, portCategory, defaultValue)
                    { DisplayNameKey = port.DisplayNameKey, Hint = port.Hint, Advanced = port.Advanced, Hidden = port.Hidden, Call = port.Call, After = port.After, EnabledWhen = Condition(port.EnabledWhen) });
            }
        }
        List<GraphOutputPortDefinition>? outputs = null;
        if (node.OutputPorts is not null)
        {
            outputs = [];
            var outputIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var port in node.OutputPorts)
            {
                if (port is null || !IsIdentifier(port.Id) || !outputIds.Add(port.Id!) ||
                    string.IsNullOrWhiteSpace(port.Name) ||
                    (port.PortType is not null && (string.IsNullOrWhiteSpace(port.PortType) || port.PortType.Length > 128)) ||
                    outputs.Count >= 32)
                    throw new InvalidDataException("Invalid output port definition.");
                if (!TryPortCategory(port.Category, category, out var portCategory))
                    throw new InvalidDataException("Invalid output port category.");
                var portType = port.PortType ?? node.PortType;
                if (node.Runtime is not null && portCategory == GraphPortCategory.Signal && portType != "Signal")
                    throw new InvalidDataException("Signal output ports must use the Signal type.");
                outputs.Add(new GraphOutputPortDefinition(port.Id!, port.Name, port.PortType, portCategory)
                    { DisplayNameKey = port.DisplayNameKey, Hint = port.Hint, Advanced = port.Advanced, SingleValue = SingleValueRule.Parse(port.SingleValue, node.InputPorts?.Select(input => input?.Id)),
                      Passes = NodeRoles.Passes(port.Passes, inputs), Space = NodeRoles.Word("space", port.Space, NodeRoles.OutputSpaces) });
            }
            // Topology: a Custom Topology, whose rule graph uses the Render Graph contract machinery.
            // Attribute: Point Attributes (#106), whose value graph runs once per point of a Point Set.
            if (node.RendererTarget is not (null or "Cpu" or "Gpu" or "Both" or "Topology" or "Attribute" or "Preview"))
                throw new InvalidDataException("RendererTarget must be Cpu, Gpu, Both, Topology, Attribute or Preview.");
            if (outputs.Count == 0 && node.Runtime?.Execution != "signal" && node.RendererTarget is null && !node.Sink)
                throw new InvalidDataException("Output port definitions must not be empty. A node that gives nothing says \"sink\": true.");
        }
        var parameterIds = new HashSet<string>(StringComparer.Ordinal);
        foreach (var parameter in node.Parameters ?? [])
        {
            if (parameter is null || !IsIdentifier(parameter.Id) || !parameterIds.Add(parameter.Id!) ||
                string.IsNullOrWhiteSpace(parameter.Name) || string.IsNullOrWhiteSpace(parameter.Type) ||
                parameter.Type.Length > 128 || !NodeParameter.IsValidValue(parameter.Type, parameter.DefaultValue))
                throw new InvalidDataException("Invalid node parameter definition.");
            if (parameter.Type.StartsWith("enum:", StringComparison.Ordinal) &&
                (!GraphEnumDefinition.TryGetTypeId(parameter.Type, out var enumId) ||
                 !GraphEnumDefinition.All.TryGetValue(enumId, out var enumDefinition) ||
                 !enumDefinition.Values.Any(item => item.Value == parameter.DefaultValue.GetInt32())))
                throw new InvalidDataException("Unknown enum or invalid default enum value.");
            NodeParameterEditorDefinition? editor = null;
            if (parameter.Editor is { } config)
            {
                if (string.IsNullOrWhiteSpace(config.Kind) || config.Kind.Length > 128 ||
                    (config.Step is { } step && (!double.IsFinite(step) || step <= 0)) ||
                    (config.Minimum is { } minimum && !double.IsFinite(minimum)) ||
                    (config.Maximum is { } maximum && !double.IsFinite(maximum)))
                    throw new InvalidDataException("Invalid parameter editor definition.");
                if (config.Kind == "radio" && parameter.Type != "bool")
                    throw new InvalidDataException("Radio editor requires a bool parameter.");
                if (config.Kind == "slider" &&
                    (parameter.Type is not ("float" or "int") ||
                     config.Minimum is not { } min || config.Maximum is not { } max || min >= max ||
                     (parameter.Type == "int" && (min < int.MinValue || max > int.MaxValue ||
                         Math.Truncate(min) != min || Math.Truncate(max) != max ||
                         (config.Step is { } intStep && Math.Truncate(intStep) != intStep)))))
                    throw new InvalidDataException("Invalid slider editor definition.");
                if (config.Kind is "choices" or "pictures" && (parameter.Type != "string" || config.Choices is not { Count: > 0 and <= 64 } ||
                    config.Choices.Any(choice => choice is null || string.IsNullOrWhiteSpace(choice.Name) || choice.Name.Length > 256 ||
                        choice.Value is null || choice.Value.Length > 256) ||
                    config.Choices.Select(choice => choice.Value).Distinct(StringComparer.Ordinal).Count() != config.Choices.Count ||
                    !config.Choices.Any(choice => choice.Value == parameter.DefaultValue.GetString())))
                    throw new InvalidDataException("String choices require distinct labelled values and a matching default.");
                var namesThing = NodeRoles.Things.Contains(config.Kind);
                if (namesThing && parameter.Type != "string") throw new InvalidDataException($"The name of a thing is a string, not '{parameter.Type}'.");
                if (config.Typed && !namesThing) throw new InvalidDataException($"Only the name of a thing can be \"typed\": {string.Join(", ", NodeRoles.Things)}.");
                editor = new NodeParameterEditorDefinition(config.Kind, config.Minimum, config.Maximum, config.Step, config.Choices) { Typed = config.Typed };
            }
            parameters.Add(new NodeParameterDefinition(parameter.Id!, parameter.Name, parameter.Type,
                parameter.DefaultValue.Clone())
            {
                Editor = editor, EnabledWhen = Condition(parameter.EnabledWhen), DisplayNameKey = parameter.DisplayNameKey, Hint = parameter.Hint,
                Hidden = parameter.Hidden, Advanced = parameter.Advanced, Whole = parameter.Whole,
                DescriptionKey = parameter.DescriptionKey, Gives = NodeRoles.Word("gives", parameter.Gives, NodeRoles.Things)
            });
        }
        List<DynamicPinGroupDefinition>? dynamicPins = null;
        if (node.DynamicPins is not null)
        {
            dynamicPins = [];
            foreach (var pinGroup in node.DynamicPins)
            {
                if (pinGroup is null || !IsIdentifier(pinGroup.ParameterId) || !IsIdentifier(pinGroup.IdPrefix) ||
                    string.IsNullOrWhiteSpace(pinGroup.NameTemplate) ||
                    pinGroup.Direction is not ("input" or "output") ||
                    pinGroup.MinCount < 0 ||
                    (pinGroup.MaxCount is { } maxCount &&
                     (maxCount < pinGroup.MinCount || pinGroup.DefaultCount > maxCount)) ||
                    pinGroup.DefaultCount < pinGroup.MinCount)
                    throw new InvalidDataException("Invalid dynamic pin group definition.");
                if (!TryPortCategory(pinGroup.PortCategory, category, out var pinCategory))
                    throw new InvalidDataException("Invalid dynamic pin category.");
                var isOutput = pinGroup.Direction == "output";
                if (dynamicPins.Any(existing => existing.IsOutput == isOutput && existing.IdPrefix == pinGroup.IdPrefix))
                    throw new InvalidDataException("Duplicate dynamic pin prefix.");
                if (parameterIds.Add(pinGroup.ParameterId!))
                {
                    parameters.Add(new NodeParameterDefinition(
                        pinGroup.ParameterId!, pinGroup.ParameterId!, "int",
                        JsonSerializer.SerializeToElement(pinGroup.DefaultCount)) { Hidden = true });
                }
                dynamicPins.Add(new DynamicPinGroupDefinition(
                    pinGroup.ParameterId!, isOutput, pinGroup.IdPrefix!, pinGroup.NameTemplate!,
                    pinGroup.PortType, pinCategory, pinGroup.DefaultCount, pinGroup.MinCount, pinGroup.MaxCount));
            }
        }
        foreach (var (id, when) in parameters.Select(parameter => (parameter.Id, parameter.EnabledWhen))
                     .Concat((inputs ?? []).Select(port => ("", port.EnabledWhen))))
        {
            if (when is not { } condition) continue;
            var dependency = parameters.FirstOrDefault(item => item.Id == condition.Parameter);
            if (dependency is null || dependency.Id == id ||
                !condition.Values.Any() || !condition.Values.All(value => NodeParameter.IsValidValue(dependency.Type, value)))
                throw new InvalidDataException("Invalid parameter enable condition.");
        }
        if (node.TypeId == Guid.Parse("8f4bc759-b775-41ab-a7da-2ac5c17e29ed") &&
            (node.Kind != "Comment" ||
             !parameters.Any(item => item.Id == "text" && item.Type == "string") ||
             !parameters.Any(item => item.Id == "width" && item.Type == "float") ||
             !parameters.Any(item => item.Id == "height" && item.Type == "float") ||
             !parameters.Any(item => item.Id == "image" && item.Type == "commentImage")))
            throw new InvalidDataException("Invalid built-in comment definition.");
        GraphRuntimeDefinition? runtime = null;
        if (node.Runtime is { } runtimeFile)
        {
            if (runtimeFile.Kind != "custom" || runtimeFile.AbiVersion < 1 ||
                runtimeFile.Execution is not ("parameter" or "signal") ||
                (runtimeFile.Execution == "parameter" &&
                 (inputs?.Any(port => port.Category == GraphPortCategory.Signal) == true ||
                  outputs?.Any(port => port.Category == GraphPortCategory.Signal) == true)))
                throw new InvalidDataException("Invalid custom runtime declaration.");
            var dataInputCount = inputs?.Count(port => port.Category == GraphPortCategory.Parameter) ?? 0;
            var signalInputCount = inputs?.Count(port => port.Category == GraphPortCategory.Signal) ?? 0;
            var effectiveRuntimeOutputs = node.Kind is "CpuParticleEmitterRuntimeSphere" or "CpuParticleEmitterRuntimeBox" or "CpuParticleEmitterRuntimeCircle"
                ? outputs?.Where(port => port.Id != "normal").ToList()
                : outputs;
            var dataOutputCount = effectiveRuntimeOutputs?.Count(port => port.Category == GraphPortCategory.Parameter) ?? 0;
            var signalOutputCount = effectiveRuntimeOutputs?.Count(port => port.Category == GraphPortCategory.Signal) ?? 0;
            // #144 custom ABI v2 (VfxProgram.CustomNodeCompilation): up to 16 typed inputs and 8 typed outputs.
            if (dataInputCount > 16 || signalInputCount > 1 ||
                (runtimeFile.Execution == "parameter" &&
                 (dataOutputCount is < 1 or > 8 || signalOutputCount != 0 ||
                  effectiveRuntimeOutputs!.Where(port => port.Category == GraphPortCategory.Parameter)
                      .Any(port => !IsRuntimeNumericType(port.PortType ?? node.PortType)))) ||
                (runtimeFile.Execution == "signal" &&
                 (dataOutputCount != 0 || signalOutputCount > 4)))
                throw new InvalidDataException("Custom runtime ports do not match the execution declaration.");
            runtime = new GraphRuntimeDefinition(runtimeFile.Kind, runtimeFile.AbiVersion, runtimeFile.Execution);
        }
        RenderGraphContract? renderGraph = null;
        if (node.RenderGraph is not null || node.RendererTarget is not null)
        {
            if (node.RendererTarget is null)
                throw new InvalidDataException("Only renderer definitions declare a Render Graph contract.");
            renderGraph = RenderGraphContract.Parse(node.RenderGraph?.Outputs, matrices: node.RendererTarget == "Preview") with { Strip = node.RenderGraph?.Strip == true };
        }
        if (node.Renderer is not null)
        {
            if (node.RendererTarget is not ("Cpu" or "Gpu" or "Both"))
                throw new InvalidDataException("Only a renderer definition (rendererTarget Cpu, Gpu or Both) names a \"renderer\".");
            ProjectRenderers.ValidateName(node.Renderer);
        }
        var cards = new Dictionary<string, RendererCard>(StringComparer.Ordinal);
        foreach (var (context, card) in node.RendererCards ?? [])
        {
            if (node.RendererTarget is null)
                throw new InvalidDataException("Only renderer definitions declare renderer cards.");
            if (!RendererCardContext.All.Contains(context) || card is null || string.IsNullOrWhiteSpace(card.Name))
                throw new InvalidDataException($"Renderer card '{context}' needs a known context ({string.Join(", ", RendererCardContext.All)}) and a name.");
            var targets = card.Targets ?? [RenderTargets.Framebuffer];
            if (targets.Count == 0 || targets.Distinct(StringComparer.Ordinal).Count() != targets.Count ||
                targets.Any(target => target is not (RenderTargets.Framebuffer or RenderTargets.RenderTexture)))
                throw new InvalidDataException($"Renderer card '{context}' targets must be distinct and among framebuffer, renderTexture.");
            cards.Add(context, new RendererCard(card.Name, card.DisplayNameKey) { Targets = targets.AsReadOnly() });
        }
        // Every renderer card sits under one Target (post-process.md §1.2) and has a place in the Draw Stack
        // (sort-order.md §3): hidden parameters every renderer gets, project renderers too (RendererParameters).
        if (cards.Count > 0) RendererParameters.Add(parameters, cards);
        if (node.PixelOperator is not null) parameters.Add(ProceduralGraph.Exposure());
        if (ProceduralGeometryGraph.PinStageOf(node.GeometryOperator) is not null) parameters.Add(ProceduralGraph.Exposure());
        var kind = new GraphNodeKind(isStandard ? node.Kind! : node.TypeId.ToString("D"));
        var definition = new GraphNodeDefinition(kind, node.TypeId, node.Namespace, node.Name, node.PortType, category, node.Group)
        {
            TypeName = node.Kind!,
            Content = content,
            AnyPins = any,
            IsInternalRuntime = node.Internal,
            IsListed = node.Listed,
            Roles = NodeRoles.Of(node, Condition(node.BirthsWhen), Condition(node.SpaceWhen), inputs, parameters),
            DisplayNameKey = node.DisplayNameKey,
            DescriptionKey = node.DescriptionKey,
            GroupNameKey = node.GroupNameKey,
            Keywords = ParseKeywords(node.Keywords),
            Call = node.Call is null || node.Call.Split('.').All(IsIdentifier) ? node.Call : throw new InvalidDataException("Invalid \"call\" of a node definition."),
            RendererTarget = node.RendererTarget,
            Renderer = node.Renderer,
            PixelOperator = node.PixelOperator,
            GeometryOperator = node.GeometryOperator,
            IsCalculation = node.Calculation,
            Places = NodePlaces.Parse(node.Places, renderer: !string.IsNullOrEmpty(node.RendererTarget)),
            Needs = EngineFeatures.ParseNeeds(node.Needs),
            RenderGraph = renderGraph,
            RendererCards = cards,
            Parameters = parameters.AsReadOnly(),
            InputPorts = inputs?.AsReadOnly(),
            OutputPorts = outputs?.AsReadOnly(),
            DynamicPins = dynamicPins?.AsReadOnly(),
            Runtime = runtime,
            Conversions = node.Conversions is { } conversions ? conversions.AsReadOnly() : []
        };
        GraphConversionRegistry.ValidateDefinition(definition);
        ids.Add(node.TypeId);
        names.Add(qualifiedName);
        definitions.Add(definition);
    }

    /// <summary>
    /// #114: a maths node of a picture's graph names the node of the other graphs that it is ("sharedNode"). What its file leaves
    /// out comes from there: its name, the names of its pins (outputs by their place) and its values with their defaults.
    /// </summary>
    private static void Share(NodeFile node, GraphNodeDefinition shared)
    {
        node.Name ??= shared.Name;
        node.DisplayNameKey ??= shared.DisplayNameKey;
        foreach (var port in node.InputPorts ?? [])
        {
            if (shared.InputPorts?.FirstOrDefault(item => item.Id == port.Id) is not { } same) throw new InvalidDataException($"'{shared.Name}' has no input '{port.Id}'.");
            (port.Name, port.DisplayNameKey, port.Hint) = (port.Name ?? same.Name, port.DisplayNameKey ?? same.DisplayNameKey, port.Hint ?? (port.Name is null ? same.Hint : null));
            port.Call ??= same.Call;
        }
        // Many nodes with one output do not write it down: it is called Value.
        foreach (var (port, same) in (node.OutputPorts ?? []).Zip(shared.OutputPorts ?? [new("value", "Value")]))
            (port.Name, port.DisplayNameKey, port.Hint) = (port.Name ?? same.Name, port.DisplayNameKey ?? same.DisplayNameKey, port.Hint ?? (port.Name is null ? same.Hint : null));
        foreach (var parameter in (node.Parameters ?? []).Where(parameter => parameter.Type is null))
        {
            if (shared.Parameters.FirstOrDefault(item => item.Id == parameter.Id) is not { } same) throw new InvalidDataException($"'{shared.Name}' has no value '{parameter.Id}'.");
            (parameter.Name, parameter.DisplayNameKey, parameter.Hint, parameter.Type, parameter.DefaultValue) = (same.Name, same.DisplayNameKey, same.Hint, same.Type, same.DefaultValue);
        }
    }

    private static IReadOnlyList<string> ParseKeywords(List<string>? keywords) =>
        keywords is null ? [] :
        keywords.Count <= 16 && keywords.All(keyword => !string.IsNullOrWhiteSpace(keyword) && keyword.Length <= 64)
            ? keywords.AsReadOnly()
            : throw new InvalidDataException("Node keywords must be at most 16 non-empty words of at most 64 characters.");

    private static bool TryPortCategory(string? value, GraphPortCategory fallback, out GraphPortCategory category)
    {
        category = fallback;
        return value is null || Enum.TryParse(value, ignoreCase: false, out category) && Enum.IsDefined(category);
    }

    private static bool IsRuntimeNumericType(string type) =>
        type is "Float" or "Bool" or "FloatX2" or "FloatX3" or "FloatX4" or "Color" or "Location";

    internal static bool IsIdentifier(string? value) =>
        !string.IsNullOrEmpty(value) && (char.IsLetter(value[0]) || value[0] == '_') &&
        value.Skip(1).All(ch => char.IsLetterOrDigit(ch) || ch == '_');

    internal sealed class NodeFile
    {
        public int SchemaVersion { get; set; }
        public Guid TypeId { get; set; }
        public string? Namespace { get; set; }
        public string? Kind { get; set; }
        public string? Name { get; set; }
        public string? DisplayNameKey { get; set; }
        public string? DescriptionKey { get; set; }
        public string? GroupNameKey { get; set; }
        public string? Group { get; set; }
        /// <summary>The place in the lists of the standard nodes, in steps of 10 so that one fits between.</summary>
        public int? Order { get; set; }
        public bool Internal { get; set; }
        public bool Sink { get; set; }
        public bool Listed { get; set; } = true;
        // What the node is: NodeRoles.
        public string? Draws { get; set; }
        public string? Collects { get; set; }
        public string? From { get; set; }
        public string? Births { get; set; }
        public ParameterConditionFile? BirthsWhen { get; set; }
        public string? Space { get; set; }
        public ParameterConditionFile? SpaceWhen { get; set; }
        public string? SpaceUnlessWired { get; set; }
        public double[]? Size { get; set; }
        public List<string>? Keywords { get; set; }
        public string? RendererTarget { get; set; }
        public string? Renderer { get; set; }
        public string? PixelOperator { get; set; }
        public string? SharedNode { get; set; }
        public string? Call { get; set; }
        public string? GeometryOperator { get; set; }
        public bool Calculation { get; set; }
        public JsonElement Places { get; set; }
        public List<string>? Needs { get; set; }
        public string? PortType { get; set; }
        public string? PortCategory { get; set; }
        public List<NodeParameterFile>? Parameters { get; set; }
        public List<InputPortFile>? InputPorts { get; set; }
        public List<OutputPortFile>? OutputPorts { get; set; }
        public List<DynamicPinFile>? DynamicPins { get; set; }
        public RuntimeFile? Runtime { get; set; }
        public List<string>? Content { get; set; }
        public string? ResultLine { get; set; }
        public List<GraphConversionDefinition>? Conversions { get; set; }
        public RenderGraphContract.RenderGraphFile? RenderGraph { get; set; }
        public Dictionary<string, RendererCardFile?>? RendererCards { get; set; }
    }

    internal sealed class RendererCardFile
    {
        public string? Name { get; set; }
        public string? DisplayNameKey { get; set; }
        public List<string>? Targets { get; set; }
    }

    internal sealed class DynamicPinFile
    {
        public string? ParameterId { get; set; }
        public string? Direction { get; set; }
        public string? IdPrefix { get; set; }
        public string? NameTemplate { get; set; }
        public string? PortType { get; set; }
        public string? PortCategory { get; set; }
        public int DefaultCount { get; set; } = 2;
        public int MinCount { get; set; } = 1;
        public int? MaxCount { get; set; } = 32;
    }

    internal sealed class InputPortFile
    {
        public string? Id { get; set; }
        public string? Name { get; set; }
        public string? Hint { get; set; }
        public string? DisplayNameKey { get; set; }
        public bool Advanced { get; set; }
        public bool Hidden { get; set; }
        public string? Call { get; set; }
        public string? After { get; set; }
        public ParameterConditionFile? EnabledWhen { get; set; }
        public string? PortType { get; set; }
        public string? Category { get; set; }
        public JsonElement DefaultValue { get; set; }
    }

    internal sealed class OutputPortFile
    {
        public string? Id { get; set; }
        public string? Name { get; set; }
        public string? Hint { get; set; }
        public string? DisplayNameKey { get; set; }
        public bool Advanced { get; set; }
        public string? PortType { get; set; }
        public string? Category { get; set; }
        public JsonElement SingleValue { get; set; }
        public List<string>? Passes { get; set; }
        public string? Space { get; set; }
    }

    internal sealed class RuntimeFile
    {
        public string? Kind { get; set; }
        public int AbiVersion { get; set; }
        public string? Execution { get; set; }
    }

    internal sealed class NodeParameterFile
    {
        public bool Whole { get; set; }
        public string? DescriptionKey { get; set; }
        public string? Gives { get; set; }
        public bool Hidden { get; set; }
        public bool Advanced { get; set; }
        public string? Id { get; set; }
        public string? Name { get; set; }
        public string? Hint { get; set; }
        public string? DisplayNameKey { get; set; }
        public string? Type { get; set; }
        public JsonElement DefaultValue { get; set; }
        public ParameterEditorFile? Editor { get; set; }
        public ParameterConditionFile? EnabledWhen { get; set; }
    }

    private static NodeParameterCondition? Condition(ParameterConditionFile? when)
    {
        if (when is null) return null;
        var expected = when.Expected.ValueKind != JsonValueKind.Undefined;
        if (expected == (when.NotExpected.ValueKind != JsonValueKind.Undefined))
            throw new InvalidDataException("An enable condition requires exactly one of equals or notEquals.");
        return new(when.Parameter ?? "", (expected ? when.Expected : when.NotExpected).Clone(), Negate: !expected);
    }

    internal sealed class ParameterConditionFile
    {
        public string? Parameter { get; set; }
        [JsonPropertyName("equals")]
        public JsonElement Expected { get; set; }
        [JsonPropertyName("notEquals")]
        public JsonElement NotExpected { get; set; }
    }

    internal sealed class ParameterEditorFile
    {
        public List<NodeParameterChoice>? Choices { get; set; }
        public string? Kind { get; set; }
        public double? Minimum { get; set; }
        public double? Maximum { get; set; }
        public double? Step { get; set; }
        public bool Typed { get; set; }
    }
}

public sealed record GraphInputPortDefinition(
    string Id, string Name, string? PortType = null, GraphPortCategory? Category = null,
    JsonElement? DefaultValue = null, string? GroupHeader = null)
{
    private readonly string? _toolTip;
    /// <summary>#395: the name of the pin in the effect language, where its id is no word that somebody could read: a value of an inner node, a case of an enum.
    /// English, whatever language the editor has. Null: the id. A value with the same id has this name too, and the id is still read.</summary>
    public string? Call { get; init; }
    public string? DisplayNameKey { get; init; }
    public bool Advanced { get; init; }
    // Internal wiring the compiler adds (shown only when something is connected).
    public bool Hidden { get; init; }
    // Shown only while this other input is wired: a row of inputs that grows as it is filled (#192, Geometry Merge).
    public string? After { get; init; }
    // Read only while a parameter of the node has this value; otherwise shown only when something is wired to it.
    public NodeParameterCondition? EnabledWhen { get; init; }
    /// <summary>What the name does not say: the type, the range, a condition. In the tooltip, not in the row.</summary>
    public string? Hint { get; init; }
    public string ToolTip { get => _toolTip ?? ParameterNames.Full(Name, Hint); init => _toolTip = value; }
    public bool HasGroupHeader => !string.IsNullOrEmpty(GroupHeader);

    /// <summary>"Ring: bend" as the line "Ring" above the pin and the label "bend"; no line without a colon.</summary>
    public (string? Prefix, string Label) SplitName()
    {
        var name = Name;
        var colon = name.IndexOf(": ", StringComparison.Ordinal);
        if (colon > 0) return (CleanDuplicateParenthesis(name[..colon]), name[(colon + 2)..]);
        var fullColon = name.IndexOf('：');
        if (fullColon > 0 && fullColon + 1 < name.Length)
            return (CleanDuplicateParenthesis(name[..fullColon]), name[(fullColon + 1)..].TrimStart());
        return (null, name);
    }

    private static string CleanDuplicateParenthesis(string prefix)
    {
        if (prefix.EndsWith(')') && prefix.LastIndexOf(" (", StringComparison.Ordinal) is var open and > 0)
        {
            var outer = prefix[..open];
            var inner = prefix[(open + 2)..^1];
            if (string.Equals(outer, inner, StringComparison.Ordinal)) return outer;
        }
        return prefix;
    }
}
public sealed record GraphOutputPortDefinition(
    string Id, string Name, string? PortType = null, GraphPortCategory? Category = null)
{
    public string? DisplayNameKey { get; init; }
    public bool Advanced { get; init; }
    /// <summary>What the name does not say: the type, the range, a condition. In the tooltip, not in the row.</summary>
    public string? Hint { get; init; }
    public string ToolTip => ParameterNames.Full(Name, Hint);
    /// <summary>When this output of an image node is one number in all four channels (node JSON "singleValue"); null: never.</summary>
    public SingleValueRule? SingleValue { get; init; }
    /// <summary>The inputs whose Signal comes out here (node JSON "passes"). Empty: a Signal starts here.</summary>
    public IReadOnlyList<string> Passes { get; init; } = [];
    /// <summary>What a place or a matrix at this output follows (node JSON "space"): "world" or "emitter". Null: it says nothing.</summary>
    public string? Space { get; init; }
}
