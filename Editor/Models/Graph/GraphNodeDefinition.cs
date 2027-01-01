using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Services.Gpu;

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
    private static readonly string[] LegacyKinds = ["Float", "FloatX2", "FloatX3", "FloatX4", "Int32", "Signal", "FloatFCurve"];

    public override GraphNodeKind Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
    {
        if (reader.TokenType == JsonTokenType.String && reader.GetString() is { } value)
        {
            var legacy = LegacyKinds.FirstOrDefault(kind => string.Equals(kind, value, StringComparison.OrdinalIgnoreCase));
            return new GraphNodeKind(legacy ?? (Guid.TryParse(value, out var id) ? id.ToString("D") : value));
        }
        if (reader.TokenType == JsonTokenType.Number && reader.TryGetInt32(out var index) && index >= 0 && index < LegacyKinds.Length)
            return new GraphNodeKind(LegacyKinds[index]);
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

public sealed record GraphNodeDefinition(
    GraphNodeKind Kind,
    Guid TypeId,
    string Namespace,
    string Name,
    string PortType,
    GraphPortCategory PortCategory,
    string Group)
{
    private static readonly JsonSerializerOptions SerializerOptions = new() { PropertyNameCaseInsensitive = true };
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
    private static readonly Dictionary<Guid, string> BuiltInIds = GeometryNodeCatalog.WithBuiltInIds(ImageNodeCatalog.WithBuiltInIds(CpuParticleNodeCatalog.WithBuiltInIds(QuaternionRandomNodeCatalog.WithBuiltInIds(new()
    {
        [Guid.Parse("65db6000-5d15-4f11-83da-650000000001")] = "DebugText",
        [Guid.Parse("65db6000-5d15-4f11-83da-650000000002")] = "DebugModel",
        [Guid.Parse("57980d8e-701f-443c-91f6-8db56a09d2fc")] = "GpuParticle",
        [Guid.Parse("3c1f9a4e-82d7-4b6a-9f15-6e2d0a7b5c01")] = "Fluid2D",
        [Guid.Parse("3c1f9a4e-82d7-4b6a-9f15-6e2d0a7b5c03")] = "Fluid3D",
        [GraphLayers.FieldLayerTypeId] = GraphLayers.FieldLayerKind,
        [GraphLayers.TopologyLayerTypeId] = GraphLayers.TopologyLayerKind,
        [GraphLayers.AttributeLayerTypeId] = GraphLayers.AttributeLayerKind,
        [PreviewMotionGraph.ContainerTypeId] = PreviewMotionGraph.ContainerKind,
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c09")] = PreviewMotionGraph.CopyKind,
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c40")] = "PointSetOutput",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c41")] = "PointSetParticles",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c56")] = "PointSetEvents",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c42")] = "PointSetTopology",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c43")] = "PointSetEngineMesh",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c44")] = "PointSetSkeletalMesh",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c45")] = "PointSetWeight",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c46")] = "PointSetProceduralSpline",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c47")] = "PointSetEngineSpline",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c48")] = "PointSetExternalPoints",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c49")] = "PointSetAttributes",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c4a")] = "PointSetPoint",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c4b")] = "PointSetNoise",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c4c")] = "PointSetSort",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c4d")] = "PointSetConstrain",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c4e")] = "PointSetConstraintShape",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c70")] = "PointSetTexture",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c71")] = "PointSetFile",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c72")] = "PointSetText",
        [Guid.Parse("5a1c3510-9e47-4d2b-8f60-351000000001")] = "VertexAnimation",
        [GraphLayers.ParticleConnectLayerTypeId] = GraphLayers.ParticleConnectLayerKind,
        [GraphLayers.ParticleTopologyLayerTypeId] = GraphLayers.ParticleTopologyLayerKind,
        [GraphLayers.ParticleConstraintLayerTypeId] = GraphLayers.ParticleConstraintLayerKind,
        [GraphLayers.LocalFieldLayerTypeId] = GraphLayers.LocalFieldLayerKind,
        [GraphLayers.LocalTopologyLayerTypeId] = GraphLayers.LocalTopologyLayerKind,
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c10")] = "WorldFieldCollectParticles",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c11")] = "WorldFieldPublishAttractor",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c12")] = "WorldFieldCollectFields",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c13")] = "WorldFieldSceneDepth",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c14")] = "WorldFieldCollectExternal",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c50")] = "WorldFieldComposite",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c58")] = "WorldFieldCarry",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c51")] = "WorldFieldProcedural",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c52")] = "WorldFieldDerived", [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c57")] = "WorldFieldLineVelocity",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c53")] = "WorldFieldSimulation",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c54")] = "WorldFieldCollectFluids", [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c55")] = "WorldFieldGather",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c61")] = "WorldFieldSdf",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c62")] = "WorldFieldSdfShape",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c20")] = "TopologySource",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c21")] = "TopologyOutput",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c22")] = "TopologyTrail",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c23")] = "TopologyChain",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c24")] = "TopologyRadial",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c25")] = "TopologySpatial",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c26")] = "TopologyShortestPath",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c27")] = "TopologyPropagation",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c28")] = "TopologySequential",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c2f")] = "TopologyPointOrder",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5cd1")] = "TopologySurfaceEdges",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c29")] = "TopologyMerge",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c2a")] = "TopologyFilter",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c2b")] = "TopologyCustom",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c2c")] = "TopologyPoint",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c2d")] = "TopologyNearestPoint",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c2e")] = "TopologyBirthOffset",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c31")] = "TopologyInterpolate",
        [Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c30")] = "FlowMapField",
        [Guid.Parse("559e479a-b5f0-4c2e-9ef4-9334a9b646c3")] = "DirectDraw",
        [Guid.Parse("89e9b18d-9ea2-48c0-bb26-a89000000001")] = "ProceduralModel",
        [Guid.Parse("89e9b18d-9ea2-48c0-bb26-a89000000002")] = "ProceduralTexture",
        [Guid.Parse("89e9b18d-9ea2-48c0-bb26-a89000000003")] = "ProceduralMaterial",
        [Guid.Parse("864fea49-8719-4c36-a7d1-1f3000000004")] = "CpuParticleRibbonRenderer",
        [Guid.Parse("864fea49-8719-4c36-a7d1-1f3000000005")] = "GpuParticleRibbonRenderer",
        [Guid.Parse("864fea49-8719-4c36-a7d1-1f3000000002")] = "RibbonPointList",
        [Guid.Parse("864fea49-8719-4c36-a7d1-1f3000000003")] = "RibbonPointHistory",
        [Guid.Parse("19aa71e5-b3c7-453d-860e-baad3b9d0fc4")] = "Float",
        [Guid.Parse("d98eb6f5-ee2e-432a-9450-09e44dcc42e3")] = "FloatX2",
        [Guid.Parse("7ef61949-53c4-41fb-aabd-840b0a4680f7")] = "FloatX3",
        [Guid.Parse("0a613e91-1039-478e-9ca7-b8555a67f988")] = "FloatX4",
        [Guid.Parse("c7410281-9b6e-46f0-9bb7-334cc3b40767")] = "Int32",
        [Guid.Parse("b102696d-6e2b-4b90-b5be-fafc9df53cf6")] = "Bool",
        [Guid.Parse("c1a7f310-8e40-4b88-9000-000000000001")] = "Reroute",
        [Guid.Parse("c1a7f310-8e40-4b88-9000-000000000002")] = "NamedRerouteDeclaration",
        [Guid.Parse("c1a7f310-8e40-4b88-9000-000000000003")] = "NamedRerouteUsage",
        [Guid.Parse("a40e6f94-c2c1-48ed-9a7b-2087c422ad5a")] = "Signal",
        [Guid.Parse("48f83fc4-4030-4b67-8cb6-11198f4b1701")] = "Sequence",
        [Guid.Parse("f54171ee-4aa3-498b-b2ff-8c9983fc1501")] = "FloatFCurve",
        [Guid.Parse("149e6e41-9976-4b69-a74c-3f6e6b254e5a")] = "GraphGroup",
        [Guid.Parse("c0bc50ea-c514-41a2-9b28-9c2c931d2821")] = "SpawnableGroup",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000001")] = "GroupInputFloat",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000002")] = "GroupInputVector2",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000003")] = "GroupInputVector3",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000004")] = "GroupInputVector4",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000005")] = "GroupInputColor",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000006")] = "GroupInputSignal",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000007")] = "GroupInputMatrix",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000011")] = "GroupOutputFloat",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000012")] = "GroupOutputVector2",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000013")] = "GroupOutputVector3",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000014")] = "GroupOutputVector4",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000015")] = "GroupOutputColor",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000016")] = "GroupOutputSignal",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000017")] = "GroupOutputMatrix",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000018")] = "GroupInputInt32",
        [Guid.Parse("1774de17-a97b-4e31-b200-000000000019")] = "GroupOutputInt32",
        [Guid.Parse("1774de17-a97b-4e31-b200-00000000001a")] = "GroupInputBool",
        [Guid.Parse("1774de17-a97b-4e31-b200-00000000001b")] = "GroupOutputBool",
        [Guid.Parse("bc2bc610-42ce-4b6a-9fd2-000000000007")] = "BoolToFloat",
        [Guid.Parse("fb8c8a83-0c9d-4870-98a1-08c0ee800006")] = "SpawnInputBool",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec110000000a")] = "SpawnOutputBool",
        [Guid.Parse("f43ba0db-ea8c-4c27-93ec-2da000000001")] = "InputProperty",
        [Guid.Parse("65a9b50f-23dd-47bc-b845-1d89bf630001")] = "InstanceInputProperty",
        [Guid.Parse("65a9b50f-23dd-47bc-b845-1d89bf630002")] = "InstanceOutputProperty",
        [Guid.Parse("65a9b50f-23dd-47bc-b845-1d89bf630003")] = "InstanceInputSignal",
        [Guid.Parse("65a9b50f-23dd-47bc-b845-1d89bf630004")] = "InstanceOutputSignal",
        [Guid.Parse("f43ba0db-ea8c-4c27-93ec-2da000000002")] = "InputSignal",
        [Guid.Parse("f43ba0db-ea8c-4c27-93ec-2da000000003")] = "OutputProperty",
        [Guid.Parse("f43ba0db-ea8c-4c27-93ec-2da000000004")] = "OutputSignal",
        [Guid.Parse("7ff078d2-dce1-42b0-93fb-b40200000001")] = "GameIoRuntimeOutputSignal",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec1100000001")] = "LifeTime",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000011")] = "ForceCurrent",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000012")] = "ForceEffect",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000020")] = "CurrentPhase",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000021")] = "PhaseTime",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000022")] = "EnterStart",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000023")] = "EnterLoop",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000024")] = "EnterEnd",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000005")] = "LoopClock",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000006")] = "QualityBranch",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000101")] = "And",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000102")] = "Or",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000103")] = "Xor",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000104")] = "Not",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000105")] = "LogicRuntimeBool",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000106")] = "LogicRuntimeSelectFloat",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000107")] = "LogicRuntimeSelectVector2",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000108")] = "LogicRuntimeSelectVector3",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000109")] = "LogicRuntimeSelectVector4",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c00000010a")] = "LogicRuntimeSelectColor",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c00000010b")] = "LogicRuntimeSelectMatrix",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c00000010c")] = "LogicRuntimeBranchCondition",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000110")] = "Select",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000111")] = "Branch",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000130")] = "Variable",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000133")] = "VariableRuntimeValue",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000134")] = "VariableRuntimeSet",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000131")] = "ReadVariable",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000140")] = "PointSet",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000132")] = "SetVariable",
        [Guid.Parse("6de117f0-f386-4cc6-a43d-920000000001")] = "ParticleEmission",
        [Guid.Parse("6de117f0-f386-4cc6-a43d-920000000003")] = "EmitterContext",
        [Guid.Parse("6de117f0-f386-4cc6-a43d-920000000004")] = "PreviousValue",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000009")] = "TemporalPreviousFloat",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c00000000a")] = "TemporalPreviousVector2",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c00000000b")] = "TemporalPreviousVector3",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c00000000c")] = "TemporalPreviousVector4",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c00000000d")] = "TemporalPreviousValid",
        [Guid.Parse("6de117f0-f386-4cc6-a43d-920000000002")] = "EmissionStart",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000008")] = "EmissionBurst",
        [Guid.Parse("e9778c40-209b-4ce8-918d-35c000000007")] = "SignalCaptureVector4",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e0")] = "InstanceAge",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e1")] = "InstanceRemaining",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e2")] = "InstanceNormalizedAge",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e3")] = "OwnerDestroy",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e4")] = "Delay",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e5")] = "OnDestroy",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e6")] = "RuntimeEffectAge",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e7")] = "DeltaTime",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e8")] = "RealEffectAge",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249e9")] = "RealInstanceAge",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249ea")] = "RealDeltaTime",
        [Guid.Parse("c982e1be-8f78-4d28-9a65-4f4aa45249eb")] = "EffectAge",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000001")] = "LifecycleRuntimeRemaining",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000002")] = "LifecycleRuntimeNormalizedAge",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000050")] = "Scalability",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000051")] = "QualityTier",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000053")] = "FinishStateActive",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000054")] = "FinishStateTime",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000055")] = "FinishStateProgress",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000056")] = "FinishState",
        [Guid.Parse("5e1d0166-7a1d-4e2b-9c3f-000000000001")] = "GradientNoise",
        [Guid.Parse("5e1d0166-7a1d-4e2b-9c3f-000000000002")] = "Fbm",
        [Guid.Parse("5e1d0166-7a1d-4e2b-9c3f-000000000003")] = "Turbulence",
        [Guid.Parse("5e1d0166-7a1d-4e2b-9c3f-000000000004")] = "CurlNoise",
        [Guid.Parse("5e1d0167-7a1d-4e2b-9c3f-000000000001")] = "CollidePlane",
        [Guid.Parse("5e1d0167-7a1d-4e2b-9c3f-000000000002")] = "CollideSphere",
        [Guid.Parse("5e1d0167-7a1d-4e2b-9c3f-000000000003")] = "CollideBox",
        [Guid.Parse("5e1d0167-7a1d-4e2b-9c3f-000000000562")] = "CollideField",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000052")] = "PointSetCount",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000347")] = "BurstPerEvent",
        [Guid.Parse("4a94e882-39e8-4efb-92c7-180000000348")] = "EventOfParticle",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec1100000002")] = "OnStart",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec1100000003")] = "SpawnOutputVector3",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec1100000004")] = "SpawnOutputFloat",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec1100000005")] = "SpawnOutputVector2",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec1100000006")] = "SpawnOutputVector4",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec1100000007")] = "SpawnOutputColor",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec1100000008")] = "SpawnInputSignal",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec1100000009")] = "SpawnOutputSignal",
        [Guid.Parse("eb710a39-f520-4c02-9140-ec110000000b")] = "SpawnOutputMatrix",
        [Guid.Parse("fb8c8a83-0c9d-4870-98a1-08c0ee800001")] = "SpawnInputFloat",
        [Guid.Parse("fb8c8a83-0c9d-4870-98a1-08c0ee800002")] = "SpawnInputVector2",
        [Guid.Parse("fb8c8a83-0c9d-4870-98a1-08c0ee800003")] = "SpawnInputVector3",
        [Guid.Parse("fb8c8a83-0c9d-4870-98a1-08c0ee800004")] = "SpawnInputVector4",
        [Guid.Parse("fb8c8a83-0c9d-4870-98a1-08c0ee800005")] = "SpawnInputColor",
        [Guid.Parse("fb8c8a83-0c9d-4870-98a1-08c0ee800007")] = "SpawnInputMatrix",
        [Guid.Parse("8f4bc759-b775-41ab-a7da-2ac5c17e29ed")] = "Comment",
        [Guid.Parse("e97a5832-31c5-461c-b7bb-c176c804c115")] = "Time",
        [Guid.Parse("c6de2a2a-a44b-41cb-8173-3c417a92bca5")] = "Add",
        [Guid.Parse("a49f3240-e62f-4d86-b3ab-312246e72db2")] = "Subtract",
        [Guid.Parse("3fec134e-1d88-438c-bbf2-4c8ead69bdaa")] = "Multiply",
        [Guid.Parse("3983558b-d822-44be-81c7-274fd62d62be")] = "Divide",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000001")] = "AddVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000002")] = "SubtractVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000003")] = "MultiplyVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000004")] = "DivideVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000005")] = "AddVector3",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000006")] = "SubtractVector3",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000007")] = "MultiplyVector3",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000008")] = "DivideVector3",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000009")] = "AddVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000010")] = "SubtractVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000011")] = "MultiplyVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000012")] = "DivideVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000013")] = "ScalarToVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000014")] = "ScalarToVector3",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000015")] = "ScalarToVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000016")] = "BreakVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000017")] = "BreakVector3",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000018")] = "BreakVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000019")] = "Vector2ToVector3",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000020")] = "Vector2ToVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000021")] = "Vector3ToVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000022")] = "Vector3ToVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000023")] = "Vector4ToVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000024")] = "Vector4ToVector3",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000025")] = "MaskVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000026")] = "MaskVector3",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000027")] = "MaskVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000028")] = "ColorToVector4",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-000000000029")] = "Vector4ToColor",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-00000000002a")] = "ComposeVector2",
        [Guid.Parse("2c5e5bb8-117b-4a01-9a01-00000000002b")] = "ComposeVector3",
        [Guid.Parse("bc2bc610-42ce-4b6a-9fd2-000000000001")] = "Int32Add",
        [Guid.Parse("bc2bc610-42ce-4b6a-9fd2-000000000002")] = "Int32Subtract",
        [Guid.Parse("bc2bc610-42ce-4b6a-9fd2-000000000003")] = "Int32Multiply",
        [Guid.Parse("bc2bc610-42ce-4b6a-9fd2-000000000004")] = "Int32Divide",
        [Guid.Parse("bc2bc610-42ce-4b6a-9fd2-000000000005")] = "FloatToInt32",
        [Guid.Parse("bc2bc610-42ce-4b6a-9fd2-000000000006")] = "Int32ToFloat",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000001")] = "Abs",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000002")] = "Floor",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000003")] = "Round",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000004")] = "Sign",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000005")] = "Sqrt",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000006")] = "Pow",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000007")] = "Log",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000008")] = "Log10",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000009")] = "Sin",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000000a")] = "Cos",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000000b")] = "Tan",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000000c")] = "ATan",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000000d")] = "ATan2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000000e")] = "DegToRad",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000000f")] = "RadToDeg",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000010")] = "NormalizeRad",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000011")] = "NormalizeDeg",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000012")] = "Min",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000013")] = "Max",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000014")] = "Clamp",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000015")] = "Lerp",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000016")] = "Mad",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000017")] = "PI",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000018")] = "TwoPI",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000019")] = "LengthVector2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000001a")] = "DotVector2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000001b")] = "NormalizeVector2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000001c")] = "LengthVector3",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000001d")] = "DotVector3",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000001e")] = "NormalizeVector3",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000001f")] = "LengthVector4",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000020")] = "DotVector4",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000021")] = "NormalizeVector4",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000022")] = "CrossVector3",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000023")] = "AbsVector2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000024")] = "MinVector2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000025")] = "MaxVector2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000026")] = "LerpVector2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000027")] = "AbsVector3",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000028")] = "MinVector3",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000029")] = "MaxVector3",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000002a")] = "LerpVector3",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000002b")] = "AbsVector4",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000002c")] = "MinVector4",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000002d")] = "MaxVector4",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000002e")] = "LerpVector4",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000002f")] = "ComposeVector4",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000030")] = "Modulo",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000031")] = "Fraction",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000032")] = "Ceil",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000033")] = "Exp",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000034")] = "Exp2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000035")] = "Smoothstep",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000036")] = "InverseLerp",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000037")] = "Saturate",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000038")] = "Step",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000039")] = "Truncate",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000003a")] = "Ease",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000003b")] = "MathRuntimeFastSin",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000003c")] = "MathRuntimeFastCos",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000003d")] = "MathRuntimeFastTan",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000003e")] = "MathRuntimeFastExp",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-00000000003f")] = "MathRuntimeFastLog",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000040")] = "MathRuntimeFastATan2",
        [Guid.Parse("74305ac1-91b2-4c33-8d44-000000000041")] = "MathRuntimeFastPow",
        [Guid.Parse("05060aba-da93-4f4b-8ccf-000000000001")] = "Remap",
        [Guid.Parse("05060aba-da93-4f4b-8ccf-000000000002")] = "RemapVector2",
        [Guid.Parse("05060aba-da93-4f4b-8ccf-000000000003")] = "RemapVector3",
        [Guid.Parse("05060aba-da93-4f4b-8ccf-000000000004")] = "RemapVector4",
        [Guid.Parse("05060aba-da93-4f4b-8ccf-000000000347")] = "EvenDirections",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000101")] = "MatrixCompose",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000102")] = "MatrixBreak",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000103")] = "Transform",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000104")] = "MatrixMultiply",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000105")] = "TransformPoint",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000106")] = "TransformDirection",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000107")] = "MatrixInverse",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000108")] = "DecomposeTransform",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000010b")] = "OwnerMatrix",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000262")] = "InstanceMatrix",
        [Guid.Parse("b17b0000-0000-4000-8000-000000000102")] = "CurrentCamera",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000010d")] = "MatrixAxes",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000010e")] = "ToMatrix4x4",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000010f")] = "ToMatrix3x4",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000110")] = "ToMatrix3x3",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000111")] = "TwoPointTransform",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000001")] = "RenderView",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000002")] = "RenderParticle",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000003")] = "RenderParticleCustom",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000004")] = "RenderContext",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000005")] = "RenderOutput",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000006")] = "RenderFacing",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000007")] = "RenderRollAxes",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000008")] = "RenderOrientAxes",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000009")] = "RenderRibbonFacing",
        [Guid.Parse("4e7d6a10-5c1f-4b7e-9a10-000000000020")] = "RenderCameraWrap",
        [Guid.Parse("b17b0000-0000-4000-8000-000000000110")] = "CameraAnchor",
        [Guid.Parse("b17b0000-0000-4000-8000-000000000111")] = "OwnerDiscontinuity",
        [Guid.Parse("4bd4dd75-24f0-42cd-8159-e09c364dd6b6")] = "GpuParticleSpriteRenderer",
        [Guid.Parse("df6caa6d-55d6-4663-8593-16afca2e41d1")] = "GpuParticleModelRenderer",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000001")] = "MatrixRuntimeTransformRow0",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000002")] = "MatrixRuntimeTransformRow1",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000003")] = "MatrixRuntimeTransformRow2",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000004")] = "MatrixRuntimeTransformRow3",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000005")] = "MatrixRuntimeInverseRow0",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000006")] = "MatrixRuntimeInverseRow1",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000007")] = "MatrixRuntimeInverseRow2",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000008")] = "MatrixRuntimeInverseRow3",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000009")] = "MatrixRuntimeInverseValid",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000000a")] = "MatrixRuntimeDecomposePosition",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000000b")] = "MatrixRuntimeDecomposeRotation",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000000c")] = "MatrixRuntimeDecomposeScale",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000000d")] = "MatrixRuntimeDecomposeValid",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000000e")] = "MatrixRuntimeBoundary",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-00000000000f")] = "MatrixRuntimeOrderedTransformRow0",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000010")] = "MatrixRuntimeOrderedTransformRow1",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000011")] = "MatrixRuntimeOrderedTransformRow2",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000012")] = "MatrixRuntimeOrderedTransformRow3",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000013")] = "MatrixRuntimeDecomposeQuaternion",
        [Guid.Parse("b0af61d2-29f6-4cc9-a71e-000000000020")] = "ExtractTRMatrix"
    }))));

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
    public bool IsInternalRuntime => Namespace == "LiberaFx" &&
        (TypeName.StartsWith("TemporalPrevious", StringComparison.Ordinal) ||
         TypeName.StartsWith("MatrixRuntime", StringComparison.Ordinal) ||
         TypeName.StartsWith("LifecycleRuntime", StringComparison.Ordinal) ||
         TypeName.StartsWith("LogicRuntime", StringComparison.Ordinal) ||
         TypeName.StartsWith("VariableRuntime", StringComparison.Ordinal) ||
         TypeName.StartsWith(MathPrecision.FastPrefix, StringComparison.Ordinal) ||
         TypeName is "RuntimeEffectAge" or "RealEffectAge" or "RealInstanceAge" or "RealDeltaTime" ||
         TypeName is "String" or "InterpolationMode" || // #534: no input takes them and no runtime has them; kept so that old files open
         TypeName is "FinishStateActive" or "FinishStateTime" or "FinishStateProgress" ||
         TypeName is "CpuParticleNeighborScalar" or "CpuParticleNeighborVec3" or "CpuParticleNeighborBool" ||
         TypeName is "CpuParticleCustomRead" or "CpuParticleCustomWrite" || // #359: numbered; authors place the cards that name an attribute
         // #361: what Read Particle By ID becomes, one for each pin that is read.
         TypeName is "CpuParticleReadByIdScalar" or "CpuParticleReadByIdVec2" or "CpuParticleReadByIdVec3" or "CpuParticleReadByIdColor" ||
         TypeName is "CpuParticleReadByIdBool" or "CpuParticlePathScalar" or "CpuParticlePathBool" ||
         TypeName is "CpuParticleWorldFieldScalar" or "CpuParticleWorldFieldVec3" or "CpuParticleWorldFieldColor" ||
         TypeName is "CpuParticleWorldFieldScalarAt" or "CpuParticleWorldFieldVec3At" or "CpuParticleWorldFieldColorAt" ||
         TypeName is PreviewMotionGraph.ContainerKind or GraphLayers.FieldLayerKind or GraphLayers.TopologyLayerKind or GraphLayers.AttributeLayerKind or GraphLayers.ParticleConnectLayerKind or GraphLayers.ParticleTopologyLayerKind or GraphLayers.ParticleConstraintLayerKind or GraphLayers.LocalFieldLayerKind ||
         TypeName.StartsWith("CpuParticlePointSetRuntime", StringComparison.Ordinal) ||
         TypeName.StartsWith("CpuParticleLocationRuntime", StringComparison.Ordinal) ||
         TypeName.StartsWith("CpuParticleEmitterRuntime", StringComparison.Ordinal) ||
         TypeName.StartsWith("GameIoRuntime", StringComparison.Ordinal));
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
                AddDefinition(stream, parsed, ids, names);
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

    private static IReadOnlyList<GraphNodeDefinition> LoadAll()
    {
        var definitions = new List<GraphNodeDefinition>();
        var ids = new HashSet<Guid>();
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var directory = Path.Combine(AppContext.BaseDirectory, "Assets", "Nodes");
        var builtInPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var (id, name) in BuiltInIds)
        {
            var path = Path.Combine(directory, name + ".json");
            builtInPaths.Add(path);
            try
            {
                using var stream = File.OpenRead(path);
                AddDefinition(stream, definitions, ids, names, id);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
            {
                Trace.TraceWarning("Using embedded node definition for {0}: {1}", path, ex.Message);
                Warnings.Add($"{Path.GetFileName(path)}: {ex.Message} (using built-in definition)");
                using var stream = BuiltInAssets.Open("Nodes", name);
                AddDefinition(stream, definitions, ids, names, id);
            }
        }
        if (Directory.Exists(directory))
        {
            foreach (var path in Directory.EnumerateFiles(directory, "*.json").OrderBy(path => path, StringComparer.Ordinal))
            {
                if (builtInPaths.Contains(path) || Path.GetFileName(path).Equals("nodes.json", StringComparison.OrdinalIgnoreCase)) continue;
                try
                {
                    using var stream = File.OpenRead(path);
                    AddDefinition(stream, definitions, ids, names);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
                {
                    Trace.TraceWarning("Ignoring invalid node definition {0}: {1}", path, ex.Message);
                    Warnings.Add($"{Path.GetFileName(path)}: {ex.Message}");
                }
            }
        }

        definitions.AddRange(GraphEnumBranchSchema.NodeDefinitions);
        if (definitions.Select(item => item.TypeId).Distinct().Count() != definitions.Count ||
            definitions.Select(item => item.QualifiedName).Distinct(StringComparer.OrdinalIgnoreCase).Count() != definitions.Count)
            throw new InvalidDataException("Generated Enum node definitions conflict with the node catalog.");
        return definitions.AsReadOnly();
    }

    private static void AddDefinition(Stream stream, List<GraphNodeDefinition> definitions, HashSet<Guid> ids, HashSet<string> names, Guid? expectedId = null)
    {
        var node = JsonSerializer.Deserialize<NodeFile>(stream, SerializerOptions);
        if (node?.SharedNode is { } shared) Share(node, definitions.Find(item => item.Namespace == "LiberaFx" && item.TypeName == shared) ??
            throw new InvalidDataException($"The shared node '{shared}' is not there."));
        if (node is null || node.SchemaVersion != 1 || node.TypeId == Guid.Empty ||
            (expectedId.HasValue && node.TypeId != expectedId) ||
            !IsIdentifier(node.Kind) || string.IsNullOrWhiteSpace(node.Namespace) ||
            !node.Namespace.Split('.').All(IsIdentifier) ||
            string.IsNullOrWhiteSpace(node.Name) || string.IsNullOrWhiteSpace(node.Group) ||
            string.IsNullOrWhiteSpace(node.PortType) ||
            !Enum.TryParse(node.PortCategory, out GraphPortCategory category) || !Enum.IsDefined(category))
            throw new InvalidDataException("Invalid node definition.");
        var qualifiedName = $"{node.Namespace}.{node.Kind}";
        if (node.Namespace == "LiberaFx" && BuiltInIds.Any(item => item.Key != node.TypeId && item.Value == node.Kind))
            throw new InvalidDataException("A built-in qualified name belongs to another UUID.");
        if (ids.Contains(node.TypeId) || names.Contains(qualifiedName))
            throw new InvalidDataException("Duplicate node type UUID or qualified name.");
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
                // The id and the names of before are still read, so no two pins or values may share a word.
                foreach (var word in (port.FormerCalls ?? []).Append(port.Call).OfType<string>())
                    if (!IsIdentifier(word) || node.InputPorts.Any(other => other != port && (other?.Id == word || other?.Call == word || other?.FormerCalls?.Contains(word) == true)) || node.Parameters?.Any(item => item?.Id == word) == true)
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
                    { DisplayNameKey = port.DisplayNameKey, Hint = port.Hint, Advanced = port.Advanced, Hidden = port.Hidden, Call = port.Call, FormerCalls = port.FormerCalls ?? [], After = port.After, EnabledWhen = Condition(port.EnabledWhen) });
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
                    { DisplayNameKey = port.DisplayNameKey, Hint = port.Hint, Advanced = port.Advanced, SingleValue = SingleValueRule.Parse(port.SingleValue, node.InputPorts?.Select(input => input?.Id)) });
            }
            // Topology: a Custom Topology, whose rule graph uses the Render Graph contract machinery.
            // Attribute: Point Attributes (#106), whose value graph runs once per point of a Point Set.
            if (node.RendererTarget is not (null or "Cpu" or "Gpu" or "Both" or "Topology" or "Attribute" or "Preview"))
                throw new InvalidDataException("RendererTarget must be Cpu, Gpu, Both, Topology, Attribute or Preview.");
            if (outputs.Count == 0 && node.Runtime?.Execution != "signal" &&
                node.RendererTarget is null &&
                node.TypeId != Guid.Parse("57980d8e-701f-443c-91f6-8db56a09d2fc") &&
                !(BuiltInIds.TryGetValue(node.TypeId, out var builtInKind) &&
                  (GroupBoundarySchema.IsOutput(new GraphNodeKind(builtInKind)) ||
                   builtInKind is "OutputProperty" or "OutputSignal" or "SpawnOutputSignal" or
                       "InstanceOutputProperty" or "InstanceOutputSignal" or "DebugText" or "DebugModel" or
                       "CpuParticle" or "CpuParticleSpawn" or "CpuParticleUpdate" or "CpuParticleSpriteDraw" or
                       VariableSchema.DeclarationKind or "RenderOutput" or "ImageResult" or "GeometryResult" or "Fluid2D" or "Fluid3D" or GraphLayers.FieldLayerKind or GraphLayers.TopologyLayerKind or GraphLayers.AttributeLayerKind or GraphLayers.LocalFieldLayerKind or "PointSetOutput" or
                       "WorldFieldCollectParticles" or "WorldFieldPublishAttractor" or "WorldFieldCollectFields" or "WorldFieldSceneDepth" or "WorldFieldCollectExternal" or "WorldFieldCollectFluids" or "TopologyOutput")))
                throw new InvalidDataException("Output port definitions must not be empty.");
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
                editor = new NodeParameterEditorDefinition(config.Kind, config.Minimum, config.Maximum, config.Step, config.Choices);
            }
            parameters.Add(new NodeParameterDefinition(parameter.Id!, parameter.Name, parameter.Type,
                parameter.DefaultValue.Clone())
            {
                Editor = editor, EnabledWhen = Condition(parameter.EnabledWhen), DisplayNameKey = parameter.DisplayNameKey, Hint = parameter.Hint,
                Hidden = parameter.Hidden, Advanced = parameter.Advanced, Whole = parameter.Whole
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
        var kind = new GraphNodeKind(BuiltInIds.GetValueOrDefault(node.TypeId) ?? node.TypeId.ToString("D"));
        var definition = new GraphNodeDefinition(kind, node.TypeId, node.Namespace, node.Name, node.PortType, category, node.Group)
        {
            TypeName = node.Kind!,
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
            port.FormerCalls ??= [.. same.FormerCalls];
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

    private sealed class NodeFile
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
        public List<GraphConversionDefinition>? Conversions { get; set; }
        public RenderGraphContract.RenderGraphFile? RenderGraph { get; set; }
        public Dictionary<string, RendererCardFile?>? RendererCards { get; set; }
    }

    private sealed class RendererCardFile
    {
        public string? Name { get; set; }
        public string? DisplayNameKey { get; set; }
        public List<string>? Targets { get; set; }
    }

    private sealed class DynamicPinFile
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

    private sealed class InputPortFile
    {
        public string? Id { get; set; }
        public string? Name { get; set; }
        public string? Hint { get; set; }
        public string? DisplayNameKey { get; set; }
        public bool Advanced { get; set; }
        public bool Hidden { get; set; }
        public string? Call { get; set; }
        public List<string>? FormerCalls { get; set; }
        public string? After { get; set; }
        public ParameterConditionFile? EnabledWhen { get; set; }
        public string? PortType { get; set; }
        public string? Category { get; set; }
        public JsonElement DefaultValue { get; set; }
    }

    private sealed class OutputPortFile
    {
        public string? Id { get; set; }
        public string? Name { get; set; }
        public string? Hint { get; set; }
        public string? DisplayNameKey { get; set; }
        public bool Advanced { get; set; }
        public string? PortType { get; set; }
        public string? Category { get; set; }
        public JsonElement SingleValue { get; set; }
    }

    private sealed class RuntimeFile
    {
        public string? Kind { get; set; }
        public int AbiVersion { get; set; }
        public string? Execution { get; set; }
    }

    private sealed class NodeParameterFile
    {
        public bool Whole { get; set; }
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

    private sealed class ParameterConditionFile
    {
        public string? Parameter { get; set; }
        [JsonPropertyName("equals")]
        public JsonElement Expected { get; set; }
        [JsonPropertyName("notEquals")]
        public JsonElement NotExpected { get; set; }
    }

    private sealed class ParameterEditorFile
    {
        public List<NodeParameterChoice>? Choices { get; set; }
        public string? Kind { get; set; }
        public double? Minimum { get; set; }
        public double? Maximum { get; set; }
        public double? Step { get; set; }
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
    /// <summary>Names that the pin had in the effect language before. They are read and never written.</summary>
    public IReadOnlyList<string> FormerCalls { get; init; } = [];
    public string? DisplayNameKey { get; init; }
    public bool Advanced { get; init; }
    // Internal wiring the compiler adds (shown only when something is connected, e.g. a legacy file).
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
}
