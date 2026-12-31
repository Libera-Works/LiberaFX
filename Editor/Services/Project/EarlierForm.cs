using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Conversion;
using LiberaFx.Converter.Language;
using LiberaFx.Models;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Project;

/// <summary>#395: reads projects and modules whose graphs are JSON, the form before the text. The steps of a conversion (#564) work on it too. Nothing writes it any more.</summary>
internal static class EarlierForm
{
    private static readonly JsonSerializerOptions Options = new() { Converters = { new JsonStringEnumConverter() }, MaxDepth = 256 };
    private const string Step = "effect-as-text";

    /// <summary>A project, with its graph as the text will have it.</summary>
    public static (GraphSnapshot Graph, EarlierProject Document, ConvertedFile Conversion) Project(ReadOnlyMemory<byte> bytes)
    {
        var file = Convert(bytes);
        var document = JsonSerializer.Deserialize<EarlierProject>(file.Bytes.Span, Options) ?? throw new InvalidDataException("The project file is empty.");
        CheckVersion(document.FormatVersion);
        var graph = Arranged(ParticleEmission.Migrate(Graph(document)), file.Result);
        return (Clean(graph, out var notes), document, Renewed(file, notes));
    }

    public static (GroupAsset Asset, ConvertedFile Conversion) Module(ReadOnlyMemory<byte> bytes)
    {
        var file = Convert(bytes);
        var asset = JsonSerializer.Deserialize<GroupAsset>(file.Bytes.Span, Options) ?? throw new InvalidDataException("Group asset is empty.");
        if (asset.Graph is null) throw new InvalidDataException("Invalid group asset metadata.");
        UnknownNodes.Register([], [], [asset.Graph]);
        var graph = Clean(Arranged(ProceduralGraph.Complete(asset.Graph), file.Result), out var notes);
        return (asset with { Graph = graph }, Renewed(file, notes));
    }

    /// <summary>The steps that are missing, on a graph that was read as text: they work on the raw JSON of its nodes. Null when nothing was old.</summary>
    public static (GraphSnapshot Graph, ConversionResult Result)? Steps(GraphSnapshot graph)
    {
        if (!FileConversion.Chain.HasSteps) return null;
        var raw = JsonSerializer.SerializeToNode(new EarlierProject
        {
            Nodes = graph.Nodes.Select(node => new EarlierNode(node.Id, node.Name, node.Kind.Value, node.X, node.Y, node.Curve, node.ChildGraph, node.Parameters, node.GroupAsset, node.IsPolymorphic,
                node.GroupOverrides) { SignalKeys = node.SignalKeys }).ToList(),
            Connections = graph.Connections.Select(wire => new EarlierConnection(wire.SourceNodeId, wire.TargetNodeId, wire.TargetPortId, wire.SourcePortId)).ToList()
        }, Options)!.AsObject();
        var result = FileConversion.Chain.ConvertGraph(raw, FileConversion.Chain.CurrentVersion);
        if (!result.Changed) return (graph, result);
        var (nodes, wires) = Nodes(raw.Deserialize<EarlierProject>(Options)!);
        return (EffectForm.Of(Arranged(graph with { Nodes = nodes, Connections = wires }, result)), result);
    }

    /// <summary>
    /// The graphs that a step made in place of kernels (#562), with their cards beside each other: a step knows the JSON only, not how large a card is.
    /// What is inside a group stays where the author put it.
    /// </summary>
    private static GraphSnapshot Arranged(GraphSnapshot graph, ConversionResult result)
    {
        var made = result.Notes.Where(note => note.Kind == ConversionNoteKind.Changed && note.Step == GpuKernelsToNodesStep.StepId).Select(note => note.NodeId).ToHashSet();
        if (made.Count == 0) return graph;
        static GraphSnapshot Place(GraphSnapshot level) => level with { Nodes = SnapshotLayout.Arrange(level.Nodes, level.Connections, SnapshotLayout.Frames(level.Nodes, level.Connections)) };
        GraphSnapshot Look(GraphSnapshot level) => level with
        {
            Nodes = [.. level.Nodes.Select(node => node.ChildGraph is not { } child ? node
                : !made.Contains(node.Id) ? node with { ChildGraph = Look(child) }
                : node with
                {
                    ChildGraph = Place(child with
                    {
                        Nodes = [.. child.Nodes.Select(stage => stage.ChildGraph is { } inside && stage.Kind.Value is "CpuParticleSpawn" or "CpuParticleUpdate"
                            ? stage with { ChildGraph = Place(inside) } : stage)]
                    })
                })]
        };
        return Look(graph);
    }

    private static ConvertedFile Convert(ReadOnlyMemory<byte> bytes)
    {
        try
        {
            if (FileConversion.Chain.HasSteps) return FileConversion.Chain.Convert(bytes);
            using var document = JsonDocument.Parse(bytes, new() { MaxDepth = 256 });
            var version = document.RootElement.GetProperty("FormatVersion").GetInt32();
            CheckVersion(version);
            return new(bytes, version, new(false, []));
        }
        catch (Exception error) when (error is JsonException or InvalidOperationException or FormatException) { throw new InvalidDataException("The file cannot be read: " + error.Message, error); }
    }

    private static void CheckVersion(int version)
    {
        if (version > FormatVersions.Project)
            throw new InvalidDataException($"It was made with a newer version of LIBERA FX (project format {version}; this one reads up to {FormatVersions.Project}).");
        if (version != FormatVersions.Project) throw new InvalidDataException($"Project format version {version} is not supported.");
    }

    // The bytes are not today's form; nobody reads them again.
    private static ConvertedFile Renewed(ConvertedFile file, IReadOnlyList<ConversionNote> notes) =>
        file with { Result = new(true, [.. file.Result.Notes, .. notes, .. NotKnown(file.Bytes)]) };

    private static readonly HashSet<string> GraphMembers = [.. Members(typeof(GraphSnapshot)), .. Members(typeof(EarlierProject)), .. Members(typeof(GroupAsset))];
    private static readonly HashSet<string> NodeMembers = [.. Members(typeof(GraphNodeSnapshot)), .. Members(typeof(EarlierNode))];
    private static IEnumerable<string> Members(Type type) => type.GetProperties().Select(property => property.Name);

    /// <summary>Members that this version does not know do not come into the text. The original keeps them, and the report names them.</summary>
    private static List<ConversionNote> NotKnown(ReadOnlyMemory<byte> bytes)
    {
        var notes = new List<ConversionNote>();
        using var document = JsonDocument.Parse(bytes, new() { MaxDepth = 256 });
        void Say(JsonElement item, HashSet<string> known, Guid id, string path)
        {
            foreach (var member in item.EnumerateObject().Where(member => !known.Contains(member.Name) && member.Value.ValueKind != JsonValueKind.Null))
                notes.Add(new(ConversionNoteKind.PleaseCheck, Step, id, path, $"'{member.Name}' is not known here and is not in the converted file: {Short(member.Value)}"));
        }
        void Graph(JsonElement graph, string path)
        {
            if (graph.ValueKind != JsonValueKind.Object) return;
            Say(graph, GraphMembers, Guid.Empty, path);
            if (!graph.TryGetProperty("Nodes", out var nodes) || nodes.ValueKind != JsonValueKind.Array) return;
            foreach (var node in nodes.EnumerateArray().Where(node => node.ValueKind == JsonValueKind.Object))
            {
                var name = node.TryGetProperty("Name", out var words) && words.ValueKind == JsonValueKind.String ? words.GetString()! : "?";
                name = path.Length == 0 ? name : path + " / " + name;
                Say(node, NodeMembers, node.TryGetProperty("Id", out var saved) && saved.TryGetGuid(out var id) ? id : Guid.Empty, name);
                if (node.TryGetProperty("ChildGraph", out var child)) Graph(child, name);
            }
        }
        Graph(document.RootElement, "");
        if (document.RootElement.TryGetProperty("Graph", out var module)) Graph(module, "");
        return notes;
    }

    private static (IReadOnlyList<GraphNodeSnapshot> Nodes, IReadOnlyList<GraphConnectionSnapshot> Wires) Nodes(EarlierProject document)
    {
        if (document.Nodes is null || document.Connections is null)
            throw new InvalidDataException("The project file is missing its graph data.");
        // #117: nodes whose definition is missing open as unknown nodes (kept whole) instead of refusing the project.
        UnknownNodes.Register(
            document.Nodes.Where(node => node is not null).Select(node => (node!.Id, node.Kind)),
            document.Connections.Where(edge => edge is not null).Select(edge =>
                new GraphConnectionSnapshot(edge!.SourceNodeId, edge.TargetNodeId, edge.TargetPortId, edge.SourcePortId)),
            document.Nodes.Select(node => node?.ChildGraph));
        var nodes = new List<GraphNodeSnapshot>(document.Nodes.Count);
        foreach (var node in document.Nodes)
        {
            if (node is null || !GraphNodeDefinition.TryFind(node.Kind, out var definition))
                throw new InvalidDataException("The project contains an empty or nameless node.");
            nodes.Add(new GraphNodeSnapshot(node.Id, definition!.Kind, node.Name, node.X, node.Y,
                definition.PortType, definition.PortCategory, node.Curve, node.ChildGraph, node.Parameters,
                node.GroupAsset, node.IsPolymorphic, node.GroupOverrides) { SignalKeys = node.SignalKeys });
        }
        return (nodes, document.Connections.Select(connection => connection is null
            ? throw new InvalidDataException("The project contains an empty connection.")
            : new GraphConnectionSnapshot(connection.SourceNodeId, connection.TargetNodeId,
                connection.TargetPortId, connection.SourcePortId)).ToArray());
    }

    private static GraphSnapshot Graph(EarlierProject document)
    {
        var (nodes, connections) = Nodes(document);
        return new GraphSnapshot(nodes, connections)
        {
            AutoDestroyWhenIdle = document.AutoDestroyWhenIdle,
            WarmupTime = document.WarmupTime,
            WarmupFps = document.WarmupFps > 0 ? document.WarmupFps : WarmupSettings.DefaultFps,
            FixedStepRate = document.FixedStepRate,
            FixedStepMaxSteps = document.FixedStepMaxSteps,
            Seed = document.Seed,
            GameTags = document.GameTags,
            CurveLut = document.CurveLut,
            PreviewRange = document.PreviewRange,
            PreviewMotion = document.PreviewMotion,
            ResourceIdentities = document.ResourceIdentities,
            TargetEngines = document.TargetEngines,
            SortGroups = document.SortGroups,
            LodLevels = document.LodLevels,
            RenderView = document.RenderView,
            AssetId = document.AssetId is { } assetId && assetId != Guid.Empty ? assetId : null
        };
    }

    // ---- What the conversion to text cleans up

    /// <summary>Values that nodes had once and that nothing reads since. A value that is not listed here is kept, with its type, so nothing goes unseen.</summary>
    private static readonly Dictionary<string, string[]> Gone = new(StringComparer.Ordinal)
    {
        ["Clamp"] = ["min", "max"], // the limits are its inputs b and c
        ["CpuParticleSpriteDraw"] = ["assetPath", "textureSource"], // the picture comes from its Render Output
        ["CpuParticleRibbonRenderer"] = ["assetPath"]
    };

    /// <summary>What a card of these nodes was called when nobody had named it. One number is a Scalar now (#395); a card that keeps the old word would count as named by its author. Inputs and outputs keep theirs: games and other cards know them by it.</summary>
    private static readonly Dictionary<string, string[]> FormerNames = new(StringComparer.Ordinal)
    {
        ["CpuParticle"] = ["CPU Particle"], // #562: it runs on the CPU or the GPU
        ["BoolToFloat"] = ["Bool to Float"], ["Int32ToFloat"] = ["Int32 to Float"], ["FloatToInt32"] = ["Float to Int32 (Truncate)", "Float to Int32 (Truncate toward zero)"],
        ["FloatFCurve"] = ["Float F-Curve"], ["RandomFloat"] = ["Random Float"], ["RandomInt"] = ["Random Integer (Float)"]
    };

    private static GraphNodeSnapshot Named(GraphNodeSnapshot node) =>
        (FormerNames.TryGetValue(node.Kind.Value, out var former) ? former.Contains(node.Name) : node.Name.StartsWith("Enum Select (Float", StringComparison.Ordinal) && node.Kind.Value.StartsWith("EnumSelectFloat", StringComparison.Ordinal)) &&
        GraphNodeDefinition.Find(node.Kind) is { } definition ? node with { Name = definition.Name } : node;

    private static GraphSnapshot Clean(GraphSnapshot graph, out IReadOnlyList<ConversionNote> notes)
    {
        var said = new List<ConversionNote> { new(ConversionNoteKind.Changed, Step, Guid.Empty, "", "The graphs are saved as text from now on.") };
        GraphSnapshot Level(GraphSnapshot level, string path) => level with
        {
            Nodes = level.Nodes.Select(node =>
            {
                node = Named(node);
                var name = path.Length == 0 ? node.Name : path + " / " + node.Name;
                if (Gone.TryGetValue(node.Kind.Value, out var names) && node.Parameters?.Where(item => names.Contains(item.Id)).ToArray() is { Length: > 0 } old)
                {
                    said.Add(new(ConversionNoteKind.Changed, Step, node.Id, name, "Removed values that this node has no longer: " + string.Join(", ", old.Select(item => $"{item.Id} = {Short(item.Value)}")) + "."));
                    node = node with { Parameters = node.Parameters!.Except(old).ToArray() };
                }
                return node.ChildGraph is { } child ? node with { ChildGraph = Level(child, name) } : node;
            }).ToArray()
        };
        graph = EffectForm.Of(Level(graph, ""));
        notes = said;
        return graph;
    }

    private static string Short(JsonElement value) => value.GetRawText() is var text && text.Length > 80 ? text[..80] + "…" : text;
}
