using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The graph of a Procedural Texture or Material (#114, docs/design/procedural-nodes.md): image nodes wired to one
/// Image Result. The compiler and the card editor read it as a <see cref="ProceduralRecipe"/>, one row per image
/// node. What it has in common with a Model's graph is in <see cref="ProceduralGraph"/>.
/// </summary>
public static class ProceduralPixelGraph
{
    public const string OperatorPrefix = "libera.nodes.image/";
    public const string ResultKind = "ImageResult";
    /// <summary>The slot of a material's result that says its normal, and what it takes (#490).</summary>
    public const string NormalPort = "normal", NormalIsParameter = "normalIs";
    public static readonly string[] NormalIs = ["picture", "world"];
    // Which normal a Fresnel or Surface Normal looks at.
    private static readonly (string Parameter, string[] Names) NormalOf = ("normal", ["bent", "surface"]);
    private const string LinkParameter = "link";
    private const string Lanes = "rgba";
    private const double RowHeight = 280;
    private const string ChannelsParameter = "channels", ChannelNames = "xyzw";
    private static readonly Guid ResultStage = new("89e9b18d-9ea2-48c0-bb26-a890000000ff");
    // Particle Param's values 0-3, 4-7 and 8-11, which the compiler sets between its passes.
    private static readonly string[] ParticleParamBlocks = ["source", "lanes", "laneComponents"];

    /// <summary>The slots and the settings of a texture that repeats (#542).</summary>
    public const string StartPort = "start", NextPort = "next", RepeatParameter = "repeat";
    private static readonly string[] RepeatMirrors = ["none", "sixFold"], RepeatOutside = ["repeats", "start"];
    public static bool IsRepeatParameter(string id) => id.StartsWith(RepeatParameter, StringComparison.Ordinal);

    public static bool IsResult(GraphNodeKind kind) => kind.Value == ResultKind;

    private static readonly Lazy<IReadOnlyDictionary<string, GraphNodeDefinition>> ByOperator = new(() =>
        GraphNodeDefinition.Core.Where(item => item.PixelOperator is not null).ToDictionary(item => item.PixelOperator!, StringComparer.Ordinal));

    /// <summary>The image node that runs an operator, by its name in <see cref="ProceduralResourceSchema.PixelNames"/>, or null.</summary>
    public static GraphNodeDefinition? Definition(string name) => ByOperator.Value.GetValueOrDefault(OperatorPrefix + name);

    /// <summary>The image node that runs an operator, by its kind, or null.</summary>
    public static GraphNodeDefinition? Definition(uint kind) => Definition(ProceduralResourceSchema.PixelNames[kind]);

    /// <summary>The operator kind an image node runs (an index of <see cref="ProceduralResourceSchema.PixelNames"/>), or null.</summary>
    public static uint? Operator(GraphNodeKind kind)
    {
        if (GraphNodeDefinition.Find(kind)?.PixelOperator is not { } name) return null;
        var index = name.StartsWith(OperatorPrefix, StringComparison.Ordinal)
            ? Array.IndexOf(ProceduralResourceSchema.PixelNames, name[OperatorPrefix.Length..]) : -1;
        return index >= 0 ? (uint)index : throw new InvalidDataException($"'{kind.Value}' names an unknown image operator '{name}'.");
    }

    /// <summary>
    /// The node id of a stage that several owners share (the default stages, a preset's stages): ids are unique in a
    /// document, so each owner has its own. The conversion script derives the same ids.
    /// </summary>
    public static Guid StageId(Guid owner, Guid stage) => new(SHA256.HashData(Encoding.UTF8.GetBytes(
        $"LiberaFx.ProceduralStage.v1:{owner:D}:{stage:D}")).AsSpan(0, 16), bigEndian: true);

    public static GraphSnapshot CreateDefault(GraphNodeKind kind, Guid owner) =>
        FromRecipe(ProceduralResourceSchema.Default(ProceduralResourceSchema.Name(kind)!), owner, ownStages: false);

    /// <summary>The node with <paramref name="recipe"/> as its graph and parameters. Stages keep their ids and positions.</summary>
    public static GraphNodeSnapshot WithRecipe(GraphNodeSnapshot node, ProceduralRecipe recipe, bool ownStages = true) => node with
    {
        ChildGraph = FromRecipe(recipe, node.Id, node.ChildGraph, ownStages),
        Parameters = [.. (node.Parameters ?? []).Where(parameter => !IsOwnerParameter(node.Kind, parameter.Id)), .. OwnerParameters(node.Kind, recipe)]
    };

    public static bool IsOwnerParameter(GraphNodeKind kind, string id) => id == "resolution" ||
        ProceduralResourceSchema.Name(kind) == "ProceduralMaterial" && id is "blend" or "cutoff" or "emission" or "doubleSided" or "receivesFog";

    /// <summary>What the owner node itself keeps: a texture's size, a material's blend (a masked one's cutoff too), emission, sides, and that it receives no fog.</summary>
    public static IReadOnlyList<NodeParameterSnapshot> OwnerParameters(GraphNodeKind kind, ProceduralRecipe recipe) =>
        ProceduralResourceSchema.Name(kind) == "ProceduralMaterial"
            ? [Value("resolution", "int", recipe.Resolution), Value("blend", "string", recipe.Blend),
               .. recipe.Blend == "masked" || recipe.Cutoff != ProceduralRecipe.DefaultCutoff
                   ? new[] { Value("cutoff", "float", recipe.Cutoff) } : [],
               Value("emission", "float", recipe.Emission), Value("doubleSided", "bool", recipe.DoubleSided),
               .. recipe.ReceivesFog ? [] : new[] { Value("receivesFog", "bool", false) }]
            : [Value("resolution", "int", recipe.Resolution)];

    /// <summary>
    /// The graph of a recipe. <paramref name="ownStages"/>: the stage ids already are this owner's node ids; otherwise
    /// each becomes <see cref="StageId"/>. Nodes of <paramref name="previous"/> keep their positions, and its nodes
    /// that are no image nodes (comments) stay.
    /// </summary>
    public static GraphSnapshot FromRecipe(ProceduralRecipe recipe, Guid owner, GraphSnapshot? previous = null, bool ownStages = true)
    {
        var old = previous?.Nodes.ToDictionary(node => node.Id) ?? new();
        var ids = recipe.Operations.Select(op => ownStages ? op.Id : StageId(owner, op.Id)).ToArray();
        var columns = new int[ids.Length + 1];
        var rows = new Dictionary<int, int>();
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        // A graph that keeps no stage is laid out as a whole.
        var places = ids.Any(old.ContainsKey) ? null : Layout(recipe);
        (double X, double Y) Position(Guid id, int column)
        {
            var row = rows.GetValueOrDefault(column);
            rows[column] = row + 1;
            return old.TryGetValue(id, out var saved) ? (saved.X, saved.Y) : (80 + 300 * column, 80 + RowHeight * row);
        }
        // A stage added in the stack goes right of what it reads, on a free place; the other nodes stay where they were put.
        (double X, double Y) Beside(Guid id, (double X, double Y) place)
        {
            var sources = edges.Where(edge => edge.TargetNodeId == id).Select(edge => nodes.First(node => node.Id == edge.SourceNodeId)).ToArray();
            if (previous is null || sources.Length == 0) return place;
            var x = sources.Max(source => source.X) + 300;
            if (old.TryGetValue(id, out var saved)) return IsResult(saved.Kind) && saved.X < x ? (x, sources[0].Y) : place;
            var y = sources[0].Y;
            while (nodes.Concat(previous.Nodes).Any(node => Math.Abs(node.X - x) < 280 && Math.Abs(node.Y - y) < RowHeight - 20)) y += RowHeight;
            return (x, y);
        }
        for (var i = 0; i < ids.Length; i++)
        {
            var op = recipe.Operations[i];
            if (op.Kind >= ProceduralResourceSchema.PixelNames.Length || !ProceduralResourceSchema.IsAuthorable(op.Kind))
                throw new InvalidDataException("Invalid procedural pixel operation.");
            var definition = Definition(op.Kind)
                ?? throw new InvalidDataException($"The image node '{ProceduralResourceSchema.PixelNames[op.Kind]}' is missing.");
            var inputs = definition.InputPorts ?? [];
            for (var c = 0; c < inputs.Count; c++)
            {
                var wire = ProceduralResourceSchema.PixelWire(op, c);
                var source = (int)PixelSource.Row(wire);
                if (source == 0) continue;
                if (source > i) throw new InvalidDataException("Invalid procedural pixel operation or forward reference.");
                edges.Add(new(ids[source - 1], ids[i], inputs[c].Id, OutputPort(recipe, wire)));
                columns[i + 1] = Math.Max(columns[i + 1], columns[source] + 1);
            }
            var (x, y) = places is not null ? places[i] : Beside(ids[i], Position(ids[i], columns[i + 1]));
            nodes.Add(new(ids[i], definition.Kind, string.IsNullOrWhiteSpace(op.Name) ? definition.Name : op.Name, x, y,
                definition.PortType, definition.PortCategory, Parameters: Values(definition, op)));
        }
        var resultDefinition = GraphNodeDefinition.Find(new GraphNodeKind(ResultKind))!;
        var result = previous?.Nodes.FirstOrDefault(node => IsResult(node.Kind))?.Id ?? StageId(owner, ResultStage);
        var values = new List<NodeParameterSnapshot>();
        if (recipe.OutputRegister > 0) edges.Add(new(ids[PixelSource.Row(recipe.OutputRegister) - 1], result, "color", OutputPort(recipe, recipe.OutputRegister)));
        if (recipe.NormalRegister > 0) edges.Add(new(ids[PixelSource.Row(recipe.NormalRegister) - 1], result, NormalPort, OutputPort(recipe, recipe.NormalRegister)));
        if (recipe.Repeat is { } repeat)
        {
            foreach (var (source, port) in new[] { (repeat.Start, StartPort), (repeat.Next, NextPort) })
                if (source > 0) edges.Add(new(ids[PixelSource.Row(source) - 1], result, port, OutputPort(recipe, source)));
            values.AddRange([Value(RepeatParameter, "bool", true), Value("repeatSteps", "int", repeat.Steps), Value("repeatCells", "int", repeat.Cells),
                Value("repeatMirror", "string", RepeatMirrors[repeat.SixFold ? 1 : 0]), Value("repeatOutside", "string", RepeatOutside[repeat.KeepsStart ? 1 : 0]), Value("repeatPictures", "int", repeat.Pictures)]);
        }
        if (recipe.NormalInWorld) values.Add(Value(NormalIsParameter, "string", NormalIs[1]));
        if (recipe.OutputChannels is { } channels)
        {
            values.Add(Value("channels", "bool", true));
            for (var c = 0; c < Lanes.Length; c++)
            {
                if (channels[c].Register is { } register) edges.Add(new(ids[PixelSource.Row(register) - 1], result, Lanes[c].ToString(), OutputPort(recipe, register)));
                values.Add(Value(Lanes[c] + "Component", "int", channels[c].Channel));
                values.Add(Value(Lanes[c] + "Constant", "float", channels[c].Constant));
            }
        }
        var place = places is not null ? places[^1] : Beside(result, Position(result, columns.Max() + 1));
        nodes.Add(new(result, resultDefinition.Kind, resultDefinition.Name, place.X, place.Y, resultDefinition.PortType,
            resultDefinition.PortCategory, Parameters: values));
        // The nodes of a group are rows of the recipe.
        var kept = previous?.Nodes.Where(node => !IsResult(node.Kind) && Operator(node.Kind) is null && node.Kind != GraphNodeKind.GraphGroup).ToArray() ?? [];
        nodes.AddRange(kept);
        var keptIds = kept.Select(node => node.Id).ToHashSet();
        edges.AddRange(previous?.Connections.Where(edge => keptIds.Contains(edge.SourceNodeId) && keptIds.Contains(edge.TargetNodeId)) ?? []);
        return (previous ?? new GraphSnapshot([], [])) with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    // The first output of every image node is "value".
    private static string OutputPort(ProceduralRecipe recipe, uint source) => PixelSource.Output(source) == 0 ? "value"
        : PixelSource.Outputs(recipe.Operations[PixelSource.Row(source) - 1].Kind)[PixelSource.Output(source)].Id;

    /// <summary>
    /// The places of a recipe's stages, and of Result last. A stage goes right of what it reads, in the row of its first
    /// source, unless a wire would then run behind a node: a wire over several columns goes along the row of its source,
    /// so the nodes between leave that row free. The conversion script does the same.
    /// </summary>
    private static (double X, double Y)[] Layout(ProceduralRecipe recipe)
    {
        var count = recipe.Operations.Length;
        int[] Sources(IEnumerable<uint> sources) => sources.Select(PixelSource.Row).Where(register => register > 0).Select(register => (int)register - 1).Distinct().ToArray();
        var sources = recipe.Operations.Select((op, row) => Sources(Enumerable.Range(0, ProceduralResourceSchema.PixelInputCount(op.Kind))
            .Select(input => ProceduralResourceSchema.PixelInput(op, input)).Where(register => register <= row)))
            .Append(Sources([recipe.OutputRegister, .. (recipe.OutputChannels ?? []).Select(channel => channel.Register ?? 0), recipe.NormalRegister, recipe.Repeat?.Start ?? 0, recipe.Repeat?.Next ?? 0])).ToArray();
        var column = new int[count + 1];
        for (var i = 0; i < count; i++) column[i] = sources[i].Select(source => column[source] + 1).DefaultIfEmpty().Max();
        column[count] = column.Max() + 1;
        var row = new int[count + 1];
        var placed = new List<int>();
        foreach (var node in Enumerable.Range(0, count + 1).OrderBy(i => column[i]).ThenBy(i => i))
        {
            var first = sources[node].Length > 0 ? row[sources[node][0]] : 0;
            // Wires of other nodes that pass this column, each along the row of its source.
            var passing = placed.Where(source => column[source] < column[node] && Enumerable.Range(0, count + 1)
                .Any(target => target != node && column[target] > column[node] && sources[target].Contains(source))).Select(source => row[source]).ToArray();
            int Cost(int at) => Math.Abs(at - first) + (count + 1) * (passing.Count(wire => wire == at) +
                sources[node].Count(source => placed.Any(other => row[other] == at && column[other] > column[source] && column[other] < column[node])));
            row[node] = Enumerable.Range(0, 2 * count + 2).Where(at => !placed.Any(other => column[other] == column[node] && row[other] == at)).MinBy(Cost);
            placed.Add(node);
        }
        return Enumerable.Range(0, count + 1).Select(i => (80.0 + 300 * column[i], 80.0 + RowHeight * row[i])).ToArray();
    }

    /// <summary>
    /// The graph as a recipe. Rows keep the saved order of the nodes, each after the nodes it reads; that order is for
    /// the card editor only, the compiler takes its own from the wires (ProceduralPixelCompilation).
    /// </summary>
    public static ProceduralRecipe ToRecipe(GraphNodeKind kind, GraphSnapshot graph, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        graph = PictureGroups.Flatten(graph);
        var rows = new Rows(graph, strict: true);
        var results = graph.Nodes.Where(node => IsResult(node.Kind)).ToArray();
        if (results.Length != 1)
            throw new InvalidDataException($"The graph of a Procedural Texture or Material needs one Image Result node; it has {results.Length}.");
        rows.VisitAll();
        var result = results[0];
        var output = rows.Read(result, "color");
        if (output == 0) throw new InvalidDataException($"Wire an image node to the Color of '{result.Name}'.");
        var resultDefinition = GraphNodeDefinition.Find(result.Kind)!;
        var owner = GraphNodeDefinition.Find(kind)!;
        var material = ProceduralResourceSchema.Name(kind) == "ProceduralMaterial";
        var initial = new ProceduralRecipe();
        return initial with
        {
            Operations = rows.Operations.ToArray(),
            OutputRegister = output,
            NormalRegister = rows.Read(result, NormalPort),
            Repeat = !Read(result.Parameters, resultDefinition, RepeatParameter).GetBoolean() ? null : new()
            {
                Start = rows.Read(result, StartPort), Next = rows.Read(result, NextPort),
                Steps = Whole(result.Parameters, resultDefinition, "repeatSteps"), Cells = Whole(result.Parameters, resultDefinition, "repeatCells"),
                SixFold = Mode(result, resultDefinition, ("repeatMirror", RepeatMirrors)) == 1, KeepsStart = Mode(result, resultDefinition, ("repeatOutside", RepeatOutside)) == 1,
                Pictures = Whole(result.Parameters, resultDefinition, "repeatPictures")
            },
            NormalInWorld = Mode(result, resultDefinition, (NormalIsParameter, NormalIs)) == 1,
            OutputChannels = !Read(result.Parameters, resultDefinition, "channels").GetBoolean() ? null :
                Lanes.Select(lane => new ProceduralOutputChannel
                {
                    Register = rows.Read(result, lane.ToString()) is > 0 and var register ? register : null,
                    Channel = Whole(result.Parameters, resultDefinition, lane + "Component"),
                    Constant = Number(result.Parameters, resultDefinition, lane + "Constant")
                }).ToArray(),
            Resolution = Whole(parameters, owner, "resolution"),
            Blend = material ? Read(parameters, owner, "blend").GetString() ?? "" : initial.Blend,
            Cutoff = material ? Number(parameters, owner, "cutoff") : initial.Cutoff,
            Emission = material ? Number(parameters, owner, "emission") : initial.Emission,
            DoubleSided = material ? Read(parameters, owner, "doubleSided").GetBoolean() : initial.DoubleSided,
            ReceivesFog = !material || Read(parameters, owner, "receivesFog").GetBoolean()
        };
    }

    /// <summary>
    /// The operations that give a Texture or Material its pins. A graph that cannot compile (an unknown node, a circle,
    /// no result) still has them, so a document opens and keeps its wires whatever state its image graphs are in.
    /// </summary>
    public static IReadOnlyList<ProceduralPixelOperation> PinOperations(GraphSnapshot graph)
    {
        var rows = new Rows(PictureGroups.Flatten(graph, strict: false), strict: false);
        rows.VisitAll();
        return rows.Operations;
    }

    /// <summary>
    /// The values of a node copied into a graph whose particle parameters already have <paramref name="links"/>: renderers
    /// name a parameter by its link, so a copy beside its original gets its own, <paramref name="id"/>.
    /// </summary>
    public static IReadOnlyList<NodeParameterSnapshot>? WithOwnLink(Guid id, IReadOnlyList<NodeParameterSnapshot>? parameters, IReadOnlySet<Guid> links) =>
        LinkOf(parameters) is { } link && links.Contains(link)
            ? [.. parameters!.Select(item => item.Id == LinkParameter ? Value(LinkParameter, "string", id.ToString("D")) : item)] : parameters;

    /// <summary>The link a particle parameter node was saved with, or null.</summary>
    public static Guid? LinkOf(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(item => item.Id == LinkParameter)?.Value is { ValueKind: JsonValueKind.String } value &&
        Guid.TryParse(value.GetString(), out var link) && link != Guid.Empty ? link : null;

    /// <summary>Puts the image nodes in rows. Not strict: wires and nodes that cannot be read count as no input.</summary>
    private sealed class Rows(GraphSnapshot graph, bool strict)
    {
        private readonly Dictionary<Guid, GraphNodeSnapshot> _nodes = ById(graph, strict);
        private readonly ILookup<Guid, GraphConnectionSnapshot> _incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        private readonly Dictionary<Guid, uint> _registers = [];
        private readonly HashSet<Guid> _open = [];
        public List<ProceduralPixelOperation> Operations { get; } = [];

        // A damaged file can have one id twice; the first node then counts.
        private static Dictionary<Guid, GraphNodeSnapshot> ById(GraphSnapshot graph, bool strict)
        {
            var nodes = new Dictionary<Guid, GraphNodeSnapshot>();
            foreach (var node in graph.Nodes)
                if (!nodes.TryAdd(node.Id, node) && strict)
                    throw new InvalidDataException($"'{node.Name}' has the same id as '{nodes[node.Id].Name}': the file is damaged.");
            return nodes;
        }

        public void VisitAll()
        {
            foreach (var node in graph.Nodes) if (Operator(node.Kind) is not null) Visit(node);
        }

        /// <summary>The node that a pin reads, and the place of the output among the node's outputs.</summary>
        public (GraphNodeSnapshot? Node, int Output) Source(GraphNodeSnapshot target, string port)
        {
            var edges = _incoming[target.Id].Where(edge => edge.TargetPortId == port).ToArray();
            if (edges.Length == 0) return (null, 0);
            if (edges.Length == 1 && _nodes.TryGetValue(edges[0].SourceNodeId, out var source) && Output(source, edges[0].SourcePortId) is >= 0 and var output)
                return (source, output);
            return strict ? throw new InvalidDataException($"'{target.Name}' takes one value in its '{port}' input.") : (null, 0);
        }

        // A node that is no image node is refused, or left out, where it is read.
        private static int Output(GraphNodeSnapshot node, string? port) => port == "value" ? 0
            : Operator(node.Kind) is { } kind ? PixelSource.Outputs(kind).ToList().FindIndex(output => output.Id == port) : -1;

        /// <summary>What a pin reads as a <see cref="PixelSource"/>, after the nodes that it needs. 0: no input.</summary>
        public uint Read(GraphNodeSnapshot target, string port) => Source(target, port) is var (node, output) ? PixelSource.Of(Visit(node), output) : 0;

        private sealed record Open(GraphNodeSnapshot Node, uint Operator, GraphNodeDefinition Definition, List<uint> Sources);

        /// <summary>The register of a node, after those of the nodes it reads. 0: no input.</summary>
        public uint Visit(GraphNodeSnapshot? node)
        {
            if (Known(node) is { } done) return done;
            // A list, not recursion: a saved chain can be longer than the thread's stack is deep.
            var open = new Stack<Open>([Enter(node!)]);
            while (true)
            {
                var (reader, operation, definition, sources) = open.Peek();
                if (sources.Count < (definition.InputPorts?.Count ?? 0))
                {
                    var (source, output) = Source(reader, definition.InputPorts![sources.Count].Id);
                    if (Known(source) is { } register) sources.Add(PixelSource.Of(register, output));
                    else open.Push(Enter(source!));
                    continue;
                }
                open.Pop();
                var op = Operation(reader, definition, operation);
                for (var c = 0; c < sources.Count; c++) op = ProceduralResourceSchema.WithPixelInput(op, c, sources[c]);
                Operations.Add(op);
                var made = _registers[reader.Id] = (uint)Operations.Count;
                if (open.Count == 0) return made;
                // The node below asks again for this input, which is known now.
            }
        }

        private static Open Enter(GraphNodeSnapshot node) => new(node, Operator(node.Kind)!.Value, GraphNodeDefinition.Find(node.Kind)!, []);

        // The register of a node that has one, 0 for what cannot be read, null for a node that is now open.
        private uint? Known(GraphNodeSnapshot? node)
        {
            if (node is null) return 0;
            if (_registers.TryGetValue(node.Id, out var known)) return known;
            if (Operator(node.Kind) is null)
                return strict ? throw new InvalidDataException(UnknownNodes.IsUnknown(node.Kind)
                    ? $"'{node.Name}' is an unknown node: its definition ({node.Kind.Value}) is not installed."
                    : $"'{node.Name}' cannot be used in the graph of a Procedural Texture or Material yet.") : 0u;
            if (!_open.Add(node.Id))
                return strict ? throw new InvalidDataException(
                    $"'{node.Name}' reads its own value: the image nodes are wired in a circle.") : 0u;
            return null;
        }
    }

    private static ProceduralPixelOperation Operation(GraphNodeSnapshot node, GraphNodeDefinition definition, uint kind)
    {
        var values = new float[12];
        for (var index = 0; index < values.Length; index++)
            if (ProceduralResourceSchema.PixelParameterName((int)kind, index) is { } name)
                values[index] = Number(node.Parameters, definition, ProceduralGraph.ParameterId(name));
        if (kind == 38)
            for (var block = 0; block < ParticleParamBlocks.Length; block++)
                Read(node.Parameters, definition, ParticleParamBlocks[block]).EnumerateArray().Select(value => value.GetSingle())
                    .ToArray().CopyTo(values, block * 4);
        if (kind == ProceduralResourceSchema.DisplaceKind) values[2] = ProceduralResourceSchema.MapMiddle;
        if (kind == ProceduralResourceSchema.MaskKind)
        {
            var channels = Read(node.Parameters, definition, ChannelsParameter).GetString()!;
            if (channels.Length != 4 || channels.Any(channel => !ChannelNames.Contains(channel)))
                throw new InvalidDataException($"'{node.Name}': the channels must be four of x, y, z and w, not '{channels}'.");
            for (var lane = 0; lane < 4; lane++) values[lane] = ChannelNames.IndexOf(channels[lane]);
        }
        return new()
        {
            Curve = kind == ProceduralResourceSchema.CurveKind ? CurveParameter.Parse(Read(node.Parameters, definition, "curve")) : null,
            Keys = kind == ProceduralResourceSchema.ColorRampKind && ColorKeysParameter.Parse(Read(node.Parameters, definition, "keys")) is { Length: > 0 } keys ? keys : null,
            Strips = kind == ProceduralResourceSchema.LinesKind ? LineStripsParameter.Parse(Read(node.Parameters, definition, "strips")) : null,
            LinesFrom = kind == ProceduralResourceSchema.LinesKind ? LinesFrom(node, definition) : null,
            Mode = ProceduralResourceSchema.PixelMode(kind) is { } mode ? Mode(node, definition, mode) : 0,
            Stretch = PictureCards.HasStretch(kind) && Read(node.Parameters, definition, NoiseCard.StretchParameter).GetBoolean(),
            OfSurface = ProceduralResourceSchema.HasNormalChoice(kind) && Mode(node, definition, NormalOf) == 1,
            Exposed = ProceduralGraph.ExposedBits(node.Kind, node.Parameters),
            Id = node.Id,
            Name = node.Name == definition.Name ? null : node.Name,
            Kind = kind,
            Seed = definition.Parameters.Any(parameter => parameter.Id == "seed") ? Seed(Read(node.Parameters, definition, "seed")) : 1,
            ParameterName = kind == 38 ? Read(node.Parameters, definition, "parameterName").GetString() : null,
            ParameterWidth = kind == 38 ? Whole(node.Parameters, definition, "parameterWidth") : 1,
            LinkId = kind == 38 && Guid.TryParse(Read(node.Parameters, definition, LinkParameter).GetString(), out var link) && link != node.Id ? link : Guid.Empty,
            Values = values
        };
    }

    private static PictureLineSource? LinesFrom(GraphNodeSnapshot node, GraphNodeDefinition definition) =>
        Read(node.Parameters, definition, PictureLineSource.From).GetString() != PictureLineSource.FromPointSet ? null
            : new(Read(node.Parameters, definition, PictureLineSource.PointSetId).GetString()!.Trim(), Mode(node, definition, ("seenFrom", PictureLineSource.Sides)),
                Number(node.Parameters, definition, "margin"), Number(node.Parameters, definition, "width"));

    /// <summary>An image node as its operation, without its wires.</summary>
    public static ProceduralPixelOperation ReadOperation(GraphNodeSnapshot node) => Operation(node, GraphNodeDefinition.Find(node.Kind)!, Operator(node.Kind)!.Value);

    /// <summary>The parameters of an image node with the values of <paramref name="op"/>. Others, such as locks, stay.</summary>
    public static IReadOnlyList<NodeParameterSnapshot> WithOperation(GraphNodeSnapshot node, ProceduralPixelOperation op)
    {
        var values = Values(GraphNodeDefinition.Find(node.Kind)!, op);
        return [.. (node.Parameters ?? []).Where(old => values.All(value => value.Id != old.Id)), .. values];
    }

    private static int Mode(GraphNodeSnapshot node, GraphNodeDefinition definition, (string Parameter, string[] Names) mode)
    {
        var name = Read(node.Parameters, definition, mode.Parameter).GetString();
        return Array.IndexOf(mode.Names, name) is >= 0 and var index ? index
            : throw new InvalidDataException($"'{definition.Name}' has no '{name}' for {mode.Parameter}. It has: {string.Join(", ", mode.Names)}.");
    }

    private static NodeParameterSnapshot[] Values(GraphNodeDefinition definition, ProceduralPixelOperation op)
    {
        var result = new List<NodeParameterSnapshot>();
        for (var index = 0; index < op.Values.Length; index++)
        {
            if (ProceduralResourceSchema.PixelParameterName((int)op.Kind, index) is not { } name) continue;
            var parameter = definition.Parameters.Single(item => item.Id == ProceduralGraph.ParameterId(name));
            result.Add(parameter.Type != "int" && !parameter.Type.StartsWith("enum:", StringComparison.Ordinal) ? Value(parameter.Id, parameter.Type, op.Values[index])
                : op.Values[index] == (int)op.Values[index] ? Value(parameter.Id, parameter.Type, (int)op.Values[index])
                : throw new InvalidDataException($"'{definition.Name}' takes a whole number for {parameter.Name}."));
        }
        if (op.Kind == 38)
        {
            result.Add(Value("parameterName", "string", op.ParameterName ?? ""));
            result.Add(Value("parameterWidth", "int", op.ParameterWidth));
            result.Add(Value(LinkParameter, "string", op.Link.ToString("D")));
            for (var block = 0; block < ParticleParamBlocks.Length; block++)
                result.Add(Value(ParticleParamBlocks[block], "vector4", op.Values.Skip(block * 4).Take(4).ToArray()));
        }
        if (op.Kind == ProceduralResourceSchema.MaskKind) result.Add(Value(ChannelsParameter, "string", Channels(op)));
        if (op.Kind == ProceduralResourceSchema.CurveKind) result.Add(new("curve", CurveParameter.Type, op.Curve!.ToJson()));
        if (op.Keys is { Length: > 0 } keys) result.Add(new("keys", ColorKeysParameter.Type, ColorKeysParameter.ToJson(keys)));
        if (op.Strips is { } strips) result.Add(new("strips", LineStripsParameter.Type, LineStripsParameter.ToJson(strips)));
        if (op.LinesFrom is { } source)
            result.AddRange([Value(PictureLineSource.From, "string", PictureLineSource.FromPointSet), Value(PictureLineSource.PointSetId, "string", source.PointSet),
                Value("seenFrom", "string", PictureLineSource.Sides[source.SeenFrom]), Value("margin", "float", source.Margin), Value("width", "float", source.Width)]);
        if (ProceduralResourceSchema.PixelMode(op.Kind) is { } mode && (op.Kind != ProceduralResourceSchema.ColorRampKind || op.Mode != 0)) result.Add(Value(mode.Parameter, "string", mode.Names[op.Mode]));
        if (op.OfSurface) result.Add(Value(NormalOf.Parameter, "string", NormalOf.Names[1]));
        if (PictureCards.HasStretch(op.Kind)) result.Add(Value(NoiseCard.StretchParameter, "bool", op.Stretch));
        if (definition.Parameters.Any(parameter => parameter.Id == "seed")) result.Add(Value("seed", "int", unchecked((int)op.Seed)));
        if (ProceduralGraph.ExposedValue(definition.Kind, op.Exposed) is { } exposed) result.Add(exposed);
        return result.ToArray();
    }

    /// <summary>Which channel each channel of a Mask reads, such as "zyxw".</summary>
    public static string Channels(ProceduralPixelOperation op) => string.Concat(op.Values.Take(4).Select(lane => ChannelNames[(int)lane]));

    // A seed is 32 bits without a sign; node values are signed whole numbers.
    private static uint Seed(JsonElement value) => unchecked((uint)value.GetInt32());

    private static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static JsonElement Read(IReadOnlyList<NodeParameterSnapshot>? parameters, GraphNodeDefinition definition, string id)
    {
        var parameter = definition.Parameters.Single(item => item.Id == id);
        if (parameters?.FirstOrDefault(item => item.Id == id) is not { } saved) return parameter.DefaultValue;
        return NodeParameter.IsValidValue(parameter.Type, saved.Value) ? saved.Value
            : throw new InvalidDataException($"'{definition.Name}' has an invalid value for {parameter.Name}.{CurveParameter.Why(parameter.Type, saved.Value)}");
    }
    private static int Whole(IReadOnlyList<NodeParameterSnapshot>? parameters, GraphNodeDefinition definition, string id) =>
        Read(parameters, definition, id).GetInt32();
    private static float Number(IReadOnlyList<NodeParameterSnapshot>? parameters, GraphNodeDefinition definition, string id) =>
        Read(parameters, definition, id).GetSingle();
}
