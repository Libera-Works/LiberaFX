using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>The kinds of a picture's nodes: those of <see cref="ProceduralResourceSchema.PixelNames"/>, then the new ones.</summary>
internal enum PictureKind
{
    Uv, Constant, Time, TransformUv, Linear, Radial, Ring, Stripes, Checker,
    // 9 to 15 were the noises from before the Noise card.
    WarpUv = 16, Add, Multiply, Subtract, Min, Max, Lerp, Power, Saturate, Invert,
    Smoothstep, TwoColorRamp, Channel, AlphaMask, TextureSample, Output, NormalMap, ParticleNormalizedAge, ParticleAge,
    ParticleLife, ParticleSeed, ParticleColor, ParticleParam, FlipbookUv, Compose2, Compose3, Compose4, SpriteFlipbook,
    SpriteFlipbookUv, SpriteTime, OutputChannels, DistortionRing, DepthFade, CameraFade, LodFade,
    /// <summary>Inputs: picture, map, mask (0: none). Values: strength, degrees, middle. Variant 0 the map's red along the angle, 1 its red and green.</summary>
    Displace,
    /// <summary>Inputs: UV, extra seed (0: none). Values: scale u, v, turns u, v; octaves, gain, distance, extra seed; angle, frequency, spread, seconds. Variant: the kind of PixelNoise.lsl, or <see cref="NoiseCard.VoronoiCells"/> or <see cref="NoiseCard.Blue"/>.</summary>
    Noise,
    /// <summary>As Noise, with Perlin layers.</summary>
    Curl,
    /// <summary>Input: any. <see cref="PictureNode.Curve"/>; variant 1 repeats it outside its range.</summary>
    Curve,
    /// <summary>Input: UV. Values: whole turns u, v, seconds.</summary>
    ScrollUv,
    /// <summary>Inputs: UV, extra seed (0: none). Values: tiles in a row, rows, shift of every second row of bricks, rows run up; line width, softness. Variant: a kind of <see cref="TileCard"/>.</summary>
    Tiles,
    /// <summary>Input: UV. Values: centre u, v, size, degrees; corners, dent, roundness; softness, line width. Variant: 0 polygon, 1 star.</summary>
    Shape,
    /// <summary>Inputs: UV, centre (0: the values). Values: centre u, v, scale, degrees. Variant: 0 flat, 1 along the surface of a sphere.</summary>
    PolarUv,
    /// <summary>Input: the light and its alpha. Values: how much of the view's exposure is taken out, 0 to 1 (#284).</summary>
    ExposureCompensation,
    // The maths nodes of every graph (#114). A second or third input without a wire is a value (PictureCards.InputValue).
    Divide, Clamp,
    /// <summary>Values: lower and upper end of the input's range, then of the result's. It is not limited to them.</summary>
    Remap,
    Abs, Step, Fraction, Sin, Cos,
    /// <summary>Dot, Length and Normalize: variant 0 the first two channels, 1 three, 2 all four.</summary>
    Dot, Cross, Length, Normalize,
    /// <summary>Values: the channel that each channel reads.</summary>
    Mask,
    /// <summary>One output for each channel.</summary>
    Break,
    /// <summary>Input: UV. <see cref="PictureNode.Strips"/>. Values: reach. Variant: 0 sharp corners, 1 round. A texture only.</summary>
    DistanceToLines,
    /// <summary>Values: exponent. Variant: 0 the rim is 1, 1 the middle. Input: the material's normal, if it is not the surface's own (<see cref="PixelProgramCompiler.WithNormal"/>). A material only.</summary>
    Fresnel,
    /// <summary>No values. Variant: 0 the axes of the world, 1 those of the camera. Input: as Fresnel. A material only.</summary>
    SurfaceNormal,
    /// <summary>Inputs: UV, which picture (0: the first). Values: cells to the right, cells up. Variant: 0 blended between cells, 1 the nearest one. <see cref="PictureNode.Last"/>. A texture only.</summary>
    LastPicture,
    /// <summary>No input and no values: the size of a pixel in the UV that the picture is drawn with, x across and y up.</summary>
    PixelSize,
    /// <summary>Input: the position. <see cref="PictureNode.Keys"/>; variant 0 linear, 1 smooth, 2 step.</summary>
    ColorRamp,
    /// <summary>Not a node of the author: the Normal slot of a material's result. Input: what the slot reads. Variant: 0 a normal picture, 1 a direction in the world.</summary>
    BendNormal = 1000
}

/// <summary>A key of a Color Ramp.</summary>
internal readonly record struct PictureKey(float Position, PixelRow Color);

/// <summary>
/// A node of a picture. Inputs are <see cref="PixelSource"/>s: rows counted from 1, 0 is no wire: the pixel's UV, unless its kind says otherwise. Wired has, for each
/// block of four values, one bit for each component that a wire from the effect graph writes while playing.
/// </summary>
internal sealed record PictureNode(Guid Id, PictureKind Kind, int[] Inputs, float[] Values)
{
    /// <summary>What the author calls it, for messages.</summary>
    public string Name { get; init; } = Kind.ToString();
    public uint Seed { get; init; } = 1;
    public int Variant { get; init; }
    /// <summary>Noise and Curl: the second scale counts. Off: the first is for both.</summary>
    public bool Stretch { get; init; } = true;
    public uint[] Wired { get; init; } = [];
    public GpuCurveTable? Curve { get; init; }
    public PictureKey[] Keys { get; init; } = [];
    public PictureLineStrip[] Strips { get; init; } = [];
    /// <summary>What a Last Picture reads; null outside of a Repeat.</summary>
    public PictureLast? Last { get; init; }
}

/// <summary>
/// Compiles a picture to the row form (docs/design/procedural-textures-2.md). It asks the result for its value at the pixel's
/// UV, and each node asks what it reads. Displace and Normal Map ask at another UV; one node at one UV is computed once.
/// A new kind of node needs one case in <see cref="Make"/>.
/// </summary>
internal sealed class PixelProgramCompiler
{
    private const float SmallestStep = 1e-4f, LargestStep = .25f, DefaultStep = .005f, CurlRange = .1f;
    private readonly IReadOnlyList<PictureNode> _nodes;
    private readonly PixelTables _tables = new();
    private readonly PixelIr _picture;
    /// <summary>The nodes of the author under their ids. The copies of <see cref="WithNormal"/> are one node.</summary>
    private readonly Dictionary<Guid, IrNode> _owners;
    private readonly Dictionary<IrNode, Guid> _ids;
    /// <summary>By the output of a node (<see cref="PixelSource"/>) and the UV. The steps that several outputs need exist once.</summary>
    private readonly Dictionary<(int Node, IrInstruction Uv), IrInstruction> _results = [];
    // Another output of a node at the same UV is not another run.
    private readonly HashSet<(int Node, IrInstruction Uv)> _counted = [];
    private readonly Dictionary<(PictureChannel Channel, int First), int> _heldTables = [];
    /// <summary>The node that made a UV to ask others at.</summary>
    private readonly Dictionary<IrInstruction, Guid> _moved = [];
    private readonly Dictionary<Guid, (long Runs, List<Guid> AskedBy)> _runs = [];
    private readonly bool _optimise;
    private bool _search = true;
    private IrInstruction _answer = null!;
    private Asking _asking = null!;

    private sealed class Asking(int node, IrInstruction uv, IEnumerator<(int Node, IrInstruction Uv)> steps)
    {
        public int Node => node;
        public IrInstruction Uv => uv;
        public IEnumerator<(int Node, IrInstruction Uv)> Steps => steps;
        public IrInstruction Result { get; set; } = null!;
        public bool MadeSteps { get; set; }
        public bool Waits { get; set; }
        /// <summary>For the test of the owner rule: the steps that were asked for, and the answers of other nodes.</summary>
        public List<PixelStepKind> Asked { get; } = [];
        public List<IrInstruction> Answers { get; } = [];
    }

    private PixelProgramCompiler(IReadOnlyList<PictureNode> nodes, bool optimise)
    {
        (_nodes, _optimise, _picture) = (nodes, optimise, new(_tables));
        _owners = nodes.Select(node => node.Id).Distinct().ToDictionary(id => id, id => new IrNode(id.ToString()) { Lowered = IrNodeState.Unread });
        _ids = _owners.ToDictionary(item => item.Value, item => item.Key);
    }

    /// <summary>
    /// The program of <paramref name="output"/> (counted from 1). Above <paramref name="registers"/> values are computed again.
    /// Tests turn <paramref name="optimise"/> off to compare: then each node makes its own steps, in the plain order.
    /// </summary>
    public static PixelProgram Compile(IReadOnlyList<PictureNode> nodes, int output, int registers = PixelProgram.MaximumRegisters, bool optimise = true)
    {
        if (PixelSource.Row((uint)output) is var row && (output < 1 || row < 1 || row > nodes.Count)) throw new InvalidDataException("The picture has no result.");
        var compiler = new PixelProgramCompiler(nodes, optimise);
        return compiler.Finish(compiler.Ask(output), registers);
    }

    /// <summary>The program of a Procedural Texture or Material, with the wires its effect graph has (<see cref="ProceduralLowering"/> has run).</summary>
    public static PixelProgram Compile(string kind, ProceduralRecipe recipe, GraphNodeSnapshot node, ILookup<Guid, GraphConnectionSnapshot> incoming, bool optimise = true) =>
        Compile(kind, recipe, node, Wired(node, incoming), optimise);

    /// <summary>The same with the wired components of each value block, one bit for each.</summary>
    public static PixelProgram Compile(string kind, ProceduralRecipe recipe, GraphNodeSnapshot node, Func<Guid, int, uint> wired, bool optimise = true)
    {
        var lowered = ProceduralResourceSchema.WithOutputChannels(recipe);
        var nodes = Nodes(lowered, node, wired);
        return Compile(nodes, (int)lowered.OutputRegister, kind == "ProceduralTexture" ? PixelProgram.BakeRegisters : PixelProgram.MaximumRegisters, optimise);
    }

    private static Func<Guid, int, uint> Wired(GraphNodeSnapshot node, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        var ports = incoming[node.Id].Any()
            ? (ProceduralResourceSchema.EffectiveBlocks(node).InputPorts ?? []).ToDictionary(port => port.Id, port => port.PortType, StringComparer.Ordinal) : [];
        return (stage, block) =>
        {
            var port = ProceduralResourceSchema.Port(stage, block);
            var edge = incoming[node.Id].FirstOrDefault(edge => edge.TargetPortId == port);
            if (edge is null || !ports.TryGetValue(port, out var type)) return 0;
            var width = type switch { "Float" => 1u, "FloatX2" => 3u, "FloatX3" => 7u, _ => 15u };
            return width & ProceduralLowering.WiredComponents(node.Id, stage, block, edge.SourceNodeId, incoming);
        };
    }

    private static PictureNode[] Nodes(ProceduralRecipe recipe, GraphNodeSnapshot node, Func<Guid, int, uint> wired)
    {
        // PictureLineBinding has put strips there everywhere else.
        if (recipe.Operations.FirstOrDefault(op => op.LinesFrom is not null) is { } unbound)
            throw new InvalidDataException($"'{unbound.Name ?? "Distance to Lines"}' reads the Point Set '{unbound.LinesFrom!.PointSet}', and a picture in the Attribute Graph cannot: it helps to make the Point Sets. Set Lines from to Drawn.");
        PictureNode[] nodes = [.. recipe.Operations.Select(op => new PictureNode(op.Id, (PictureKind)op.Kind, Inputs(op),
            ProceduralDefinitionWriter.Values(node, op.Id, op.Values))
        {
            Name = string.IsNullOrWhiteSpace(op.Name) ? ProceduralResourceSchema.PixelNames[op.Kind] : op.Name.Trim(),
            Seed = op.Seed, Variant = op.Mode, Stretch = op.Stretch || !PictureCards.HasStretch(op.Kind), Curve = op.Curve?.TableOver(0, 1),
            Keys = [.. (op.Keys ?? []).Select(key => new PictureKey(key.Position, new(key.Red, key.Green, key.Blue, key.Alpha)))],
            Strips = op.Strips ?? [],
            Wired = op.Kind == ProceduralResourceSchema.OutputChannelsKind ? [] : [wired(op.Id, 0), wired(op.Id, 1), wired(op.Id, 2)]
        })];
        if (recipe.Operations.Any(op => op.Kind == ProceduralResourceSchema.LastPictureKind)) nodes = Repeated(nodes, recipe);
        return recipe.NormalRegister == 0 ? nodes : WithNormal(nodes, (int)recipe.NormalRegister, recipe.NormalInWorld, row => ProceduralResourceSchema.ReadsNormal(recipe.Operations[row]));
    }

    // The rows that an output needs, its own last.
    private static List<int> Reached(PictureNode[] nodes, uint output)
    {
        var seen = new HashSet<int>();
        var open = new Stack<int>([(int)PixelSource.Row(output) - 1]);
        while (open.TryPop(out var row))
            if (row >= 0 && row < nodes.Length && seen.Add(row)) foreach (var input in nodes[row].Inputs) if (input > 0) open.Push((int)PixelSource.Row((uint)input) - 1);
        return [.. seen.Order()];
    }

    /// <summary>The nodes after the steps of a Repeat (#542): each Last Picture has the finished pictures. Without one that the result reads, no step runs.</summary>
    private static PictureNode[] Repeated(PictureNode[] nodes, ProceduralRecipe recipe)
    {
        if (!Reached(nodes, recipe.OutputRegister).Any(row => nodes[row].Kind == PictureKind.LastPicture)) return nodes;
        if (recipe.Repeat is not { } repeat)
        {
            // Without a node between them, the Result itself reads it.
            var (reader, read) = Reached(nodes, recipe.OutputRegister).SelectMany(row => nodes[row].Inputs.Where(input => input > 0).Select(input => (nodes[row], nodes[(int)PixelSource.Row((uint)input) - 1])))
                .Append((null!, nodes[(int)PixelSource.Row(recipe.OutputRegister) - 1])).First(wire => wire.Item2.Kind == PictureKind.LastPicture);
            throw new InvalidDataException($"{(reader is null ? "The Result" : $"'{reader.Name}'")} reads '{read.Name}', and there is no last picture: nothing repeats here. Turn on Repeat on the Result of this texture.");
        }
        var cells = new PictureCells(repeat.Cells, repeat.SixFold, repeat.SixFold || repeat.KeepsStart);
        byte[] Program(uint output, int number, bool start)
        {
            PictureNode[] step = [.. nodes.Select(node => node.Kind == PictureKind.LastPicture ? node with { Last = new(number, start, cells.SixFold, null) } : node)];
            PixelProgram Compiled(uint at) => Compile(step, (int)at, PixelProgram.BakeRegisters);
            var program = Compiled(output);
            var where = start ? "Start" : "Next";
            if (program.Bindings.FirstOrDefault() is { } wire)
                throw new InvalidDataException($"'{nodes.First(node => node.Id == wire.Node).Name}' has a wire from the effect graph and belongs to {where} of the Result. The steps run once, at export, so nothing there can change while the effect plays.");
            if (program.Cost.UsesTime)
                // The first node that moves by itself: those before it do not.
                throw new InvalidDataException($"'{nodes[Reached(step, output).First(row => row + 1 == PixelSource.Row(output) || Compiled((uint)row + 1).Cost.UsesTime)].Name}' moves with the time and belongs to {where} of the Result. The steps run once, at export: there is no time.");
            return program.Encode("ProceduralTexture", new ProceduralRecipe());
        }
        var held = PictureRepeats.Run(cells, repeat.Steps, repeat.Pictures, number => (Program(repeat.Start, number, true), Program(repeat.Next, number, false)));
        return [.. nodes.Select(node => node.Kind == PictureKind.LastPicture ? node with { Last = new(0, false, cells.SixFold, held) } : node)];
    }

    /// <summary>Runs the steps of repeated pictures side by side, so that <see cref="Compile(string, ProceduralRecipe, GraphNodeSnapshot, ILookup{Guid, GraphConnectionSnapshot}, bool)"/> finds them done.</summary>
    public static void Prepare(IReadOnlyList<(GraphNodeSnapshot Node, ProceduralRecipe Recipe)> textures, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        if (textures.Count < 2) return;
        void One((GraphNodeSnapshot Node, ProceduralRecipe Recipe) texture)
        {
            try { Nodes(ProceduralResourceSchema.WithOutputChannels(texture.Recipe), texture.Node, Wired(texture.Node, incoming)); }
            catch (InvalidDataException) { } // it is said where the picture is compiled
        }
        // They only wait, so they must not take the threads that the steps need.
        try { Parallel.ForEach(textures, new ParallelOptions { MaxDegreeOfParallelism = Math.Max(1, Environment.ProcessorCount / 4) }, One); }
        catch (AggregateException error) when (error.InnerExceptions.All(inner => inner is OperationCanceledException)) { throw new OperationCanceledException(PictureRepeats.Token); }
    }

    private static readonly Guid NormalSlotId = new("89e9b18d-9ea2-48c0-bb26-a890000000f1");

    /// <summary>
    /// The nodes with the Normal slot (#490): each of the <paramref name="readers"/> gets the slot's normal as its input. What feeds the slot sees the
    /// surface's own normal, so a node that looks at a normal, through others too, and stands on both sides is there twice, with one id.
    /// </summary>
    internal static PictureNode[] WithNormal(PictureNode[] nodes, int slot, bool inWorld, Func<int, bool> readers)
    {
        var looks = new bool[nodes.Length];
        // An input may stand after its reader, so go on until nothing changes.
        for (var changed = true; changed;)
        {
            changed = false;
            for (var row = 0; row < looks.Length; ++row)
                if (!looks[row] && (readers(row) || nodes[row].Inputs.Any(input => input > 0 && looks[(int)PixelSource.Row((uint)input) - 1])))
                    looks[row] = changed = true;
        }
        var result = nodes.ToList();
        var copies = new int[nodes.Length];
        for (var row = 0; row < looks.Length; ++row)
        {
            if (!looks[row]) continue;
            result.Add(nodes[row]);
            copies[row] = result.Count;
        }
        int Inside(int source) => source > 0 && copies[(int)PixelSource.Row((uint)source) - 1] is > 0 and var copy ? (int)PixelSource.Map((uint)source, _ => (uint)copy) : source;
        for (var at = nodes.Length; at < result.Count; ++at) result[at] = result[at] with { Inputs = [.. result[at].Inputs.Select(Inside)] };
        result.Add(new(NormalSlotId, PictureKind.BendNormal, [Inside(slot)], new float[12]) { Name = "Normal", Variant = inWorld ? 1 : 0 });
        for (var row = 0; row < nodes.Length; ++row) if (readers(row)) result[row] = nodes[row] with { Inputs = [result.Count] };
        return [.. result];
    }

    private static int[] Inputs(ProceduralPixelOperation op) => op.Kind == ProceduralResourceSchema.OutputChannelsKind
        ? [.. op.Values.Take(4).Select(value => (int)value)]
        : [.. Enumerable.Range(0, ProceduralResourceSchema.PixelInputCount(op.Kind)).Select(input => (int)ProceduralResourceSchema.PixelWire(op, input))];

    // A stack of open questions, not recursion: a chain can be longer than the thread's stack is deep.
    private IrInstruction Ask(int node)
    {
        var open = new Stack<Asking>();
        var waiting = new HashSet<(int, IrInstruction)>();
        void Open(int asked, IrInstruction at)
        {
            if (_results.TryGetValue((asked, at), out var known)) { _answer = known; return; }
            var row = asked < 1 ? 0 : (int)PixelSource.Row((uint)asked);
            if (row < 1 || row > _nodes.Count) throw new InvalidDataException("A picture reads a node it does not have.");
            if (!waiting.Add((asked, at))) throw new InvalidDataException("The nodes of a picture are wired in a circle.");
            open.Push(new(asked, at, Make(_nodes[row - 1], PixelSource.Output((uint)asked), at).GetEnumerator()));
        }
        var watch = PixelIr.Watch;
        Open(node, _picture.Uv);
        while (open.Count > 0)
        {
            _asking = open.Peek();
            // Every question but the first has its answer now.
            if (_asking.Waits) _asking.Answers.Add(_answer);
            if (_asking.Waits = _asking.Steps.MoveNext())
            {
                var (asked, at) = _asking.Steps.Current;
                Open(asked, at);
                continue;
            }
            _asking.Steps.Dispose();
            open.Pop();
            waiting.Remove((_asking.Node, _asking.Uv));
            _answer = _results[(_asking.Node, _asking.Uv)] = _asking.Result;
            var ran = (int)PixelSource.Row((uint)_asking.Node);
            var owner = _owners[_nodes[ran - 1].Id];
            // What it says of itself counts only if it gave no instruction.
            owner.Lowered = IrNodeState.Place;
            watch?.Lowered(owner, _asking.Asked, Alone(_nodes[ran - 1], PixelSource.Output((uint)_asking.Node), _asking));
            if (_picture.Made >= PixelProgram.MaximumRows / 2)
                throw Limit($"The picture runs more than {PixelProgram.MaximumRows / 2} steps. Pictures that are moved by themselves double " +
                    "their steps each time: make one of them a texture." + LimitRegistry.Cite("pixel-program-rows"), _nodes[ran - 1]);
            if (_asking.MadeSteps && _counted.Add((ran, _asking.Uv))) CountRun(_nodes[ran - 1].Id, _asking.Uv);
        }
        return _answer;
    }

    // The steps of a node that sees nothing of the values it reads but which are equal, and rows and the pixel's UV as they are.
    private List<PixelStepKind> Alone(PictureNode node, int output, Asking asked)
    {
        var compiler = new PixelProgramCompiler([node], _optimise);
        var outside = new IrNode("outside", fromStep: true);
        var known = new Dictionary<IrInstruction, IrInstruction> { [_picture.Uv] = compiler._picture.Uv };
        IrInstruction StandIn(IrInstruction value) => known.TryGetValue(value, out var same) ? same : known[value] = value.IsStep
            ? compiler._picture.Step(outside, new(PixelStepKind.Particle, Variant: 100 + known.Count)).Value
            : compiler._picture.Row(outside, _tables[_picture.BlockOf(value)] is var (rows, wires, links) ? compiler._tables.Rows(rows, wires, links) : 0);
        var uv = StandIn(asked.Uv);
        var alone = compiler._asking = new(1, uv, null!);
        var answers = 0;
        foreach (var _ in compiler.Make(node, output, uv)) compiler._answer = StandIn(asked.Answers[answers++]);
        return alone.Asked;
    }

    private void CountRun(Guid node, IrInstruction uv)
    {
        var (runs, askedBy) = _runs.GetValueOrDefault(node, (0, []));
        if (_moved.TryGetValue(uv, out var mover) && !askedBy.Contains(mover)) askedBy.Add(mover);
        _runs[node] = (runs + 1, askedBy);
    }

    /// <summary>
    /// Makes the steps of one output of a node at one UV. It yields each question to another node, whose answer then is in
    /// <see cref="_answer"/>, and leaves its own value in <see cref="Asking.Result"/>.
    /// </summary>
    private IEnumerable<(int Node, IrInstruction Uv)> Make(PictureNode node, int output, IrInstruction uv)
    {
        var owner = _owners[node.Id];
        var inputs = new IrInstruction?[node.Inputs.Length];
        // Displace asks its picture later, Normal Map its heights and Fresnel the normal of the material: not at this UV.
        for (var input = node.Kind switch { PictureKind.Displace => 1, PictureKind.NormalMap or PictureKind.Fresnel or PictureKind.SurfaceNormal => node.Inputs.Length, _ => 0 }; input < inputs.Length; ++input)
        {
            inputs[input] = node.Kind == PictureKind.OutputChannels && node.Inputs[input] < 0 ? null : uv;
            if (node.Inputs[input] <= 0) continue;
            yield return (node.Inputs[input], uv);
            inputs[input] = _answer;
        }
        // Only Output Channels has an input without a value.
        IrInstruction In(int input) => (input < inputs.Length ? inputs[input] : uv)!;
        IrInstruction Step(PixelStepKind kind, IrInstruction? a = null, IrInstruction? b = null, IrInstruction? c = null, IrInstruction? d = null, int table = -1, int variant = 0)
        {
            var (value, added) = _picture.Step(owner, new(kind, a, b, c, d, table, variant));
            _asking.MadeSteps |= added;
            _asking.Asked.Add(kind);
            return value;
        }
        IrInstruction Row(Lane x, Lane y = default, Lane z = default, Lane w = default) => _picture.Row(owner, Table(node, [[x, y, z, w]]));
        IrInstruction Splat(Lane lane) => Row(lane, lane, lane, lane);
        IrInstruction Lanes(IrInstruction value, int lane) => Step(PixelStepKind.Swizzle, value, Splat(lane));
        // An input of a maths node, or the node's value for it.
        IrInstruction InOr(int input) => node.Inputs[input] > 0 ? In(input) : Splat(V(PictureCards.InputValue((uint)node.Kind, input)));
        // Each lane from a lane of a, b, c or none (-1), where it is the number of `others`.
        IrInstruction Pick(IrInstruction a, IrInstruction b, IrInstruction? c, Lane[] lanes, Lane[]? others = null) => Step(PixelStepKind.OutputChannels, a, b, c, table: Table(node, [lanes, others ?? []]));
        // One step has no limit inside, so only results above the range of a register are limited, not the squares.
        IrInstruction Length2(IrInstruction value) => Step(PixelStepKind.Radial, value, Row(0, 0, 1));
        IrInstruction Length(IrInstruction value, int lanes) => lanes switch
        {
            2 => Length2(value),
            3 => Length2(Pick(Length2(value), value, null, [0, 2, -1, -1])),
            _ => Length2(Pick(Length2(value), Length2(Pick(value, value, null, [2, 3, -1, -1])), null, [0, 0, -1, -1]))
        };
        // The power of what is above 0. One step has no limit inside, so a UV or a wired number, which may be above the range of a register, is limited by a step of its own.
        IrInstruction Power(IrInstruction value, IrInstruction exponent) => value.IsStep ? Step(PixelStepKind.PowerPositive, value, exponent)
            : Step(PixelStepKind.Power, Step(PixelStepKind.Max, value, Splat(1e-6f)), exponent);
        var one = new Lane(1f);
        // For a step that reads one lane: a noise's number need not be spread over all lanes first.
        IrInstruction First(IrInstruction value) => value.IsStep && value.Call is { Kind: PixelStepKind.Swizzle, A: { } first, B: { } lanes } && lanes.Row == default(PixelRow) ? first : value;
        // The bundled ranks, each held over its pixel. The seed and its pin move the picture.
        IrInstruction Blue(IrInstruction place, int up, bool seeded)
        {
            const float side = BlueNoise.Side;
            IrInstruction pictures;
            if (IsWired(node, 0) || IsWired(node, up))
                pictures = Step(PixelStepKind.Max, Step(PixelStepKind.Floor, Step(PixelStepKind.Add, Step(PixelStepKind.Multiply,
                    Step(PixelStepKind.Round, Row(V(0), V(up))), Splat(1 / side)), Splat((side - 1) / side))), Splat(1));
            else
            {
                float Pictures(int index) => BlueNoise.Grains((int)Math.Clamp(NoiseCard.Rounded(node.Values[index]), 1, 4096)) / side;
                pictures = Row(Pictures(0), Pictures(up));
            }
            var hash = unchecked((node.Seed ^ node.Seed >> 15) * 0x2c1b3c6du);
            var at = Step(PixelStepKind.Add, Step(PixelStepKind.Multiply, place, pictures), Row((hash >> 8) % BlueNoise.Side / side, (hash >> 20) % BlueNoise.Side / side));
            if (seeded) at = Step(PixelStepKind.Add, at, Step(PixelStepKind.Multiply, Lanes(In(1), 0), Row(61.803399f, 38.196601f)));
            var pixel = Step(PixelStepKind.Min, Step(PixelStepKind.Floor, Step(PixelStepKind.Multiply, Step(PixelStepKind.Frac, at), Splat(side))), Splat(side - 1));
            return Step(PixelStepKind.Curve, Step(PixelStepKind.Linear, pixel, Row(1, side)), table: BlueTable());
        }

        // The centre of a cell from a row of section 5 as a UV, and the place inside the cell, 0 to 1. cells: how many, with 0 in z and w, because a
        // place can have more in it than a UV.
        IrInstruction Centre(IrInstruction row) => Step(PixelStepKind.OutputChannels, row, row, table: Table(node, [[2, 3, -1, -1], [0, 0, 0, 1]]));
        IrInstruction InCell(IrInstruction place, IrInstruction row, IrInstruction cells) => Step(PixelStepKind.Add, Step(PixelStepKind.Multiply, Step(PixelStepKind.Subtract, place, Centre(row)), cells), Row(.5f, .5f, 0, 1));

        var result = uv;
        switch (node.Kind)
        {
            case PictureKind.Uv: break;
            case PictureKind.Output: result = In(0); break;
            case PictureKind.Constant: result = Row(V(0), V(1), V(2), V(3)); break;
            case PictureKind.Time: result = Step(PixelStepKind.Time); break;
            case PictureKind.PixelSize:
                result = Step(PixelStepKind.PixelSize);
                if (output > 0) result = Lanes(result, output - 1);
                break;
            case PictureKind.TransformUv: result = Step(PixelStepKind.TransformUv, In(0), Row(V(0), V(1), V(2), V(3)), Row(V(4), V(5), V(6))); break;
            case PictureKind.Linear: result = Step(PixelStepKind.Linear, In(0), Row(V(0), V(1), V(2))); break;
            case PictureKind.Radial: result = Step(PixelStepKind.Radial, In(0), Row(V(0), V(1), V(2))); break;
            case PictureKind.Ring: result = Step(PixelStepKind.Ring, In(0), Row(V(0), V(1), V(2), V(3)), Row(V(4))); break;
            case PictureKind.Stripes: result = Step(PixelStepKind.Stripes, In(0), Row(V(0), V(1), V(2))); break;
            case PictureKind.Checker: result = Step(PixelStepKind.Checker, In(0), Row(V(0), V(1))); break;
            case PictureKind.WarpUv: result = Step(PixelStepKind.MoveUv, In(0), In(1), Row(V(0), 0, V(1)), Splat(1), variant: 1); break;
            case PictureKind.Add: result = Step(PixelStepKind.Add, In(0), In(1)); break;
            case PictureKind.Multiply: result = Step(PixelStepKind.Multiply, In(0), In(1)); break;
            case PictureKind.Subtract: result = Step(PixelStepKind.Subtract, In(0), In(1)); break;
            case PictureKind.Min: result = Step(PixelStepKind.Min, In(0), In(1)); break;
            case PictureKind.Max: result = Step(PixelStepKind.Max, In(0), In(1)); break;
            case PictureKind.Lerp: result = Step(PixelStepKind.Lerp, In(0), In(1), Splat(V(0))); break;
            case PictureKind.Power:
            {
                var exponent = IsWired(node, 0) ? Step(PixelStepKind.Clamp, Splat(V(0)), Splat(-32), Splat(32)) : Splat(Math.Clamp(node.Values[0], -32, 32));
                result = Power(In(0), exponent);
                break;
            }
            case PictureKind.Saturate: result = Step(PixelStepKind.Saturate, In(0)); break;
            case PictureKind.Invert: result = Step(PixelStepKind.Subtract, Splat(one), In(0)); break;
            case PictureKind.Smoothstep: result = Step(PixelStepKind.Smoothstep, Splat(Lower(node, 0, 1)), Splat(V(1)), In(0)); break;
            case PictureKind.TwoColorRamp:
            {
                // Its first and last key are values of the node, so they can be wired; Keys has those between. Variant 0 smooth, 1 linear, 2 step.
                var (from, to) = ((Lane[])[V(0), V(1), V(2), V(3)], (Lane[])[V(4), V(5), V(6), V(7)]);
                var wired = IsWired(node, 8) || IsWired(node, 9);
                if (wired && node.Variant == 0 && node.Keys.Length == 0)
                {
                    // Keys must be in order, and wired ones may change it.
                    var amount = Step(PixelStepKind.Smoothstep, Splat(Lower(node, 8, 9)), Splat(V(9)), Lanes(In(0), 0));
                    result = Step(PixelStepKind.Lerp, Row(from[0], from[1], from[2], from[3]), Row(to[0], to[1], to[2], to[3]), amount);
                    break;
                }
                var (first, last) = (Lower(node, 8, 9), V(9));
                var (low, high) = (node.Values[8], node.Values[9]);
                if (low > high) (first, last, from, to, low, high) = (last, first, to, from, high, low);
                var position = First(In(0));
                if (wired)
                {
                    // The keys between keep their places between the ends, wherever a wire puts the ends.
                    var span = Step(PixelStepKind.Subtract, Splat(last), Splat(first));
                    position = Step(PixelStepKind.Multiply, Step(PixelStepKind.Subtract, Lanes(position, 0), Splat(first)), Power(span, Splat(-1)));
                }
                float Place(float at) => !wired ? at : high > low ? (at - low) / (high - low) : .5f;
                if (!wired && low == high) low -= MathF.Max(1e-6f, MathF.Abs(low) * 2.5e-7f); // as Lower
                (float At, Lane Position, Lane[] Color)[] keys = [(wired ? 0 : low, wired ? 0 : first, from),
                    .. node.Keys.Select(key => (Place(key.Position), (Lane)Place(key.Position), (Lane[])[key.Color.X, key.Color.Y, key.Color.Z, key.Color.W])),
                    (wired ? 1 : high, wired ? 1 : last, to)];
                keys = [.. keys.OrderBy(key => key.At)];
                result = Step(PixelStepKind.ColorRamp, position, table: Table(node, [[keys.Length], .. keys.Select(key => key.Position).Chunk(4), .. keys.Select(key => key.Color)]),
                    variant: node.Variant switch { 0 => 1, 1 => 0, _ => 2 });
                break;
            }
            case PictureKind.Channel: result = Step(PixelStepKind.Swizzle, In(0), Splat(V(0))); break;
            case PictureKind.AlphaMask: result = Step(PixelStepKind.AlphaMask, In(0), In(1)); break;
            case PictureKind.TextureSample when FluidPicture.Reading(node.Values) is { } fluid:
            {
                // The lowest row of a fluid is its first, and it does not tile: turn V, and stop in the middle of the outermost cells.
                var turned = Step(PixelStepKind.Add, Step(PixelStepKind.Multiply, In(0), Row(1, -1)), Row(0, 1));
                var (across, up) = (.5f / fluid.Width, .5f / fluid.Height);
                result = Step(PixelStepKind.TextureSample, Step(PixelStepKind.Clamp, turned, Row(across, up), Row(1 - across, 1 - up)), Row(V(0)));
                if (!fluid.Straight) break;
                // The dye is the colour times its opacity.
                var alpha = Lanes(result, 3);
                var whole = Step(PixelStepKind.Multiply, result, Power(alpha, Splat(-1)));
                result = Step(PixelStepKind.OutputChannels, whole, whole, whole, result, Table(node, [[0, 1, 2, 3], [0, 0, 0, 0]]));
                break;
            }
            case PictureKind.TextureSample: result = Step(PixelStepKind.TextureSample, In(0), Row(V(0), EngineTextureWiring.Reading(node.Values))); break;
            case PictureKind.NormalMap:
            {
                var heights = new IrInstruction[4];
                var distance = Math.Clamp(node.Values[1] > 0 ? node.Values[1] : DefaultStep, SmallestStep, LargestStep);
                // 0 or less means the default distance, wired or not.
                var wired = !IsWired(node, 1) ? null : Step(PixelStepKind.Lerp, Splat(DefaultStep),
                    Step(PixelStepKind.Clamp, Splat(V(1)), Splat(SmallestStep), Splat(LargestStep)), Step(PixelStepKind.Less, Splat(0), Splat(V(1))));
                for (var side = 0; side < 4; ++side)
                {
                    var sign = side % 2 == 0 ? -1f : 1f;
                    var (across, up) = side < 2 ? (sign, 0f) : (0f, sign);
                    var offset = wired is null ? Row(across * distance, up * distance) : Step(PixelStepKind.Multiply, wired, Row(across, up));
                    var place = heights[side] = Step(PixelStepKind.Add, uv, offset);
                    _moved.TryAdd(place, node.Id);
                    if (node.Inputs[0] <= 0) continue;
                    yield return (node.Inputs[0], place);
                    heights[side] = _answer;
                }
                result = Step(PixelStepKind.NormalFromHeights, heights[0], heights[1], heights[2], heights[3], Table(node, [[V(0), V(2)]]));
                break;
            }
            case >= PictureKind.ParticleNormalizedAge and <= PictureKind.ParticleSeed:
                result = Lanes(Step(PixelStepKind.Particle), node.Kind - PictureKind.ParticleNormalizedAge);
                break;
            case PictureKind.ParticleColor: result = Step(PixelStepKind.Particle, variant: 1); break;
            case PictureKind.LodFade: result = Step(PixelStepKind.Particle, variant: 2); break;
            case PictureKind.ParticleParam:
                result = Step(PixelStepKind.ParticleParam, table: Table(node, [[V(0), V(1), V(2), V(3)], [V(4), V(5), V(6), V(7)], [V(8), V(9), V(10), V(11)]]));
                break;
            case PictureKind.FlipbookUv: result = Step(PixelStepKind.FlipbookUv, In(0), In(1), Row(V(0), V(1), V(2), V(3))); break;
            case PictureKind.Compose2: result = Step(PixelStepKind.Compose, In(0), In(1), Splat(0), Splat(0)); break;
            case PictureKind.Compose3: result = Step(PixelStepKind.Compose, In(0), In(1), In(2), Splat(0)); break;
            case PictureKind.Compose4: result = Step(PixelStepKind.Compose, In(0), In(1), In(2), In(3)); break;
            case PictureKind.SpriteFlipbook: result = Step(PixelStepKind.SpriteFlipbook, In(0), Row(V(0), EngineTextureWiring.Reading(node.Values))); break;
            case PictureKind.SpriteFlipbookUv:
            {
                IrInstruction Cell(int cell) => Step(PixelStepKind.SpriteFlipbookUv, In(0), variant: cell);
                // One cell or the other: a place between two cells is in neither.
                result = IsWired(node, 0) ? Step(PixelStepKind.Lerp, Cell(1), Cell(0), Step(PixelStepKind.Less, Splat(V(0)), Splat(.5f))) : Cell(node.Values[0] >= .5f ? 1 : 0);
                break;
            }
            case PictureKind.SpriteTime: result = Step(PixelStepKind.Swizzle, Step(PixelStepKind.SpriteTime), Splat(V(0))); break;
            case PictureKind.OutputChannels:
                result = Step(PixelStepKind.OutputChannels, In(0), In(1), In(2), In(3), Table(node,
                [
                    [.. Enumerable.Range(0, 4).Select(lane => new Lane(node.Inputs[lane] < 0 ? -1 : node.Values[4 + lane]))],
                    [V(8), V(9), V(10), V(11)]
                ]));
                break;
            case PictureKind.DistortionRing: result = Step(PixelStepKind.DistortionRing, In(0), Row(V(0), V(1), V(2))); break;
            case PictureKind.DepthFade: result = Step(PixelStepKind.DepthFade, b: Row(V(0))); break;
            case PictureKind.ExposureCompensation: result = Step(PixelStepKind.ExposureCompensation, In(0), Splat(V(0))); break;
            case PictureKind.CameraFade: result = Step(PixelStepKind.CameraFade, b: Row(V(0), V(1))); break;
            case PictureKind.Fresnel or PictureKind.SurfaceNormal:
                IrInstruction? normal = null;
                if (node.Inputs is [> 0 and var bent])
                {
                    // One normal for a pixel: a Displace above does not move it.
                    yield return (bent, _picture.Uv);
                    normal = _answer;
                }
                result = node.Kind == PictureKind.Fresnel ? Step(PixelStepKind.Fresnel, normal, Row(V(0)), variant: node.Variant) : Step(PixelStepKind.SurfaceNormal, normal, variant: node.Variant);
                break;
            case PictureKind.BendNormal: result = Step(PixelStepKind.BendNormal, In(0), variant: node.Variant); break;
            case PictureKind.Displace:
            {
                var mask = node.Inputs.Length > 2 && node.Inputs[2] > 0 ? In(2) : Splat(1);
                // Velocity: the picture goes with the flow, so each place reads where the flow comes from. V counts downwards, and the green of a flow upwards.
                var place = node.Variant == ProceduralResourceSchema.DisplaceVelocity
                    ? Step(PixelStepKind.MoveUv, uv, Step(PixelStepKind.Multiply, In(1), Row(-1, 1)), Row(V(0)), mask, variant: 1)
                    : Step(PixelStepKind.MoveUv, uv, In(1), Row(V(0), V(1), V(2)), mask, variant: node.Variant);
                _moved.TryAdd(place, node.Id);
                result = place;
                if (node.Inputs[0] <= 0) break;
                yield return (node.Inputs[0], place);
                result = _answer;
                break;
            }
            case PictureKind.ScrollUv: result = Step(PixelStepKind.ScrollUv, In(0), Row(V(0), V(1), V(2))); break;
            case PictureKind.Noise:
            case PictureKind.Curl:
            {
                var place = In(0);
                if (IsWired(node, 2) || IsWired(node, 3) || IsWired(node, 11) || node.Values[11] != 0 && (node.Values[2] != 0 || node.Values[3] != 0))
                    place = Step(PixelStepKind.ScrollUv, place, Row(V(2), V(3), V(11)));
                // A scale is whole and 1 or more, so that every noise tiles.
                Lane Whole(int index) => IsWired(node, index) ? V(index) : MathF.Max(1, NoiseCard.Rounded(node.Values[index]));
                var up = node.Stretch ? 1 : 0;
                var seeded = node.Inputs.Length > 1 && node.Inputs[1] > 0;
                // A noise without cells has one number, and the whole picture is its cell.
                if (output > 1 && node.Variant is not (>= NoiseCard.WorleyF1 and <= NoiseCard.VoronoiBorders or NoiseCard.VoronoiCells))
                {
                    result = output == 2 ? Row(.5f, .5f, 0, 1) : place == _picture.Uv ? place
                        : Step(PixelStepKind.OutputChannels, place, place, table: Table(node, [[0, 1, -1, -1], [0, 0, 0, 1]]));
                    break;
                }
                if (node.Kind == PictureKind.Noise && node.Variant == NoiseCard.Blue) { result = Blue(place, up, seeded); break; }
                var scale = Row(Whole(0), Whole(up), node.Seed & 65535, node.Seed >> 16);
                if (IsWired(node, 0) || IsWired(node, up)) scale = Step(PixelStepKind.Max, Step(PixelStepKind.Round, scale), Row(1, 1));
                var layers = seeded ? Step(PixelStepKind.Compose, Row(V(4)), Row(V(5)), Row(V(6)), In(1)) : Row(V(4), V(5), V(6), V(7));
                var gabor = node.Kind == PictureKind.Noise && node.Variant == NoiseCard.Gabor;
                var kind = node.Variant == NoiseCard.VoronoiCells ? NoiseCard.WorleyF1 : node.Variant;
                result = Step(node.Kind == PictureKind.Noise ? PixelStepKind.Noise : PixelStepKind.Curl, place, scale, layers,
                    gabor ? Row(V(8), V(9), V(10)) : null, variant: kind);
                if (node.Kind == PictureKind.Curl)
                {
                    // Still at 0.5, as every signed noise: Displace does not move there. With the usual 4 octaves 99 of 100 places are within 0 to 1.
                    result = Step(PixelStepKind.Add, Step(PixelStepKind.Multiply, result, Row(CurlRange, CurlRange)), Row(.5f, .5f, 0, 1));
                    break;
                }
                // The cells return a row of numbers (section 5 of the design); the node shows one of them in all colours and in alpha, as the other patterns do.
                var cells = kind is >= NoiseCard.WorleyF1 and <= NoiseCard.VoronoiBorders;
                if (cells) result = output switch
                {
                    0 => Lanes(result, node.Variant == NoiseCard.VoronoiCells ? 1 : 0),
                    1 => Lanes(result, 1),
                    2 => Centre(result),
                    _ => InCell(place, result, Step(PixelStepKind.Multiply, scale, Row(1, 1)))
                };
                break;
            }
            case PictureKind.Tiles:
            {
                // The rows follow from the tiles in a row, or are even: TileCard.Drawn says the same for the card.
                var seeded = node.Inputs.Length > 1 && node.Inputs[1] > 0;
                var sphere = node.Variant == TileCard.Sphere;
                var stretch = node.Stretch && !sphere;
                var up = stretch ? 1 : 0;
                var form = TileCard.Form(node.Variant);
                var (seedLow, seedHigh) = (node.Seed & 65535, node.Seed >> 16);
                IrInstruction scale;
                if (sphere && IsWired(node, 0))
                {
                    var parts = Step(PixelStepKind.Max, Step(PixelStepKind.Round, Step(PixelStepKind.Multiply, Row(V(0)), Row(.2f))), Row(1));
                    scale = Step(PixelStepKind.Compose, Step(PixelStepKind.Multiply, parts, Row(5)), Row(1), Row(seedLow), Row(seedHigh));
                }
                else if (IsWired(node, 0) || IsWired(node, up))
                {
                    var across = Step(PixelStepKind.Max, Step(PixelStepKind.Round, Row(V(0))), Row(1));
                    var rows = stretch ? Splat(V(1)) : Lanes(across, 0);
                    var part = (stretch ? 1 : form.Rows) * (form.Even ? .5f : 1);
                    var whole = Step(PixelStepKind.Max, Step(PixelStepKind.Round, Step(PixelStepKind.Multiply, rows, Splat(part))), Splat(1));
                    scale = Step(PixelStepKind.Compose, across, form.Even ? Step(PixelStepKind.Multiply, whole, Splat(2)) : whole, Row(seedLow), Row(seedHigh));
                }
                else
                {
                    var (inRow, rows) = TileCard.Drawn(node.Variant, node.Values[0], node.Values[1], stretch);
                    scale = Row(inRow, rows, seedLow, seedHigh);
                }
                var turned = node.Values[3] != 0 && !sphere;
                var more = seeded ? Step(PixelStepKind.Compose, Row(V(2)), Row(turned ? 1 : 0), Row(0), In(1)) : Row(V(2), turned ? 1 : 0);
                var row = Step(PixelStepKind.Tiles, In(0), scale, more, variant: node.Variant);
                result = output switch
                {
                    TileCard.Line => Step(PixelStepKind.Edge, row, scale, Row(V(4), V(5)), variant: sphere ? 6 : node.Variant),
                    TileCard.Distance => Lanes(row, 0),
                    TileCard.CellValue => Lanes(row, 1),
                    TileCard.Center => Centre(row),
                    // Along the surface, around the middle: 1 is from a cell's middle to the next one.
                    _ when sphere => Step(PixelStepKind.PolarUv, In(0), Centre(row), Step(PixelStepKind.Multiply, scale, Row(MathF.PI / (5 * TileCard.SphereEdge))), variant: 2),
                    _ => InCell(In(0), row, Step(PixelStepKind.Multiply, turned ? Step(PixelStepKind.Swizzle, scale, Row(1, 0, 2, 3)) : scale,
                        turned ? Row(form.Height, 1) : Row(1, form.Height)))
                };
                break;
            }
            case PictureKind.Shape:
            {
                var row = Step(PixelStepKind.Shape, In(0), Row(V(0), V(1), V(2), V(3)), Row(V(4), V(5), V(6)), variant: node.Variant);
                result = output == TileCard.ShapeDistance ? Lanes(row, 0)
                    : Step(PixelStepKind.Edge, row, Row(1, 1), Row(V(9), V(8)), variant: output == TileCard.Fill ? 5 : 4);
                break;
            }
            case PictureKind.PolarUv:
                result = Step(PixelStepKind.PolarUv, In(0), node.Inputs.Length > 1 && node.Inputs[1] > 0 ? In(1) : Row(V(0), V(1)), Row(V(2), V(3)), variant: node.Variant);
                if (output > 0) result = Lanes(result, output - 1);
                break;
            case PictureKind.Divide: result = Step(PixelStepKind.Divide, In(0), InOr(1)); break;
            case PictureKind.Clamp: result = Step(PixelStepKind.Clamp, In(0), InOr(1), InOr(2)); break;
            case PictureKind.Remap:
            {
                // The width is a constant unless it is wired. A range without width gives the lower end.
                var part = Step(PixelStepKind.Divide, Step(PixelStepKind.Subtract, In(0), Splat(V(0))), Step(PixelStepKind.Subtract, Splat(V(1)), Splat(V(0))));
                result = Step(PixelStepKind.Lerp, Splat(V(2)), Splat(V(3)), part);
                break;
            }
            case PictureKind.Abs: result = Step(PixelStepKind.Abs, In(0)); break;
            case PictureKind.Step: result = Step(PixelStepKind.Subtract, Splat(one), Step(PixelStepKind.Less, In(0), InOr(1))); break;
            case PictureKind.Fraction: result = Step(PixelStepKind.Frac, In(0)); break;
            case PictureKind.Sin: result = Step(PixelStepKind.Sin, In(0)); break;
            case PictureKind.Cos: result = Step(PixelStepKind.Cos, In(0)); break;
            case PictureKind.Dot:
            {
                // Linear is a.x * b.x + a.y * b.y + b.z: the other products come in as b.z.
                var (a, b) = (In(0), In(1));
                result = Step(PixelStepKind.Linear, a, node.Variant switch
                {
                    0 => Pick(b, b, null, [0, 1, -1, -1]),
                    1 => Pick(b, b, Step(PixelStepKind.Multiply, a, b), [0, 1, 2, -1]),
                    _ => Pick(b, b, Step(PixelStepKind.Linear, Step(PixelStepKind.Swizzle, a, Row(2, 3, 0, 1)), Pick(b, b, null, [2, 3, -1, -1])), [0, 1, 0, -1])
                });
                break;
            }
            case PictureKind.Cross:
            {
                IrInstruction Turned(IrInstruction value, Lane x, Lane y, Lane z, Lane w) => Pick(value, value, value, [x, y, z, -1], [0, 0, 0, w]);
                var (a, b) = (In(0), In(1));
                result = Step(PixelStepKind.Subtract, Step(PixelStepKind.Multiply, Turned(a, 1, 2, 0, 1), Turned(b, 2, 0, 1, 1)),
                    Step(PixelStepKind.Multiply, Turned(a, 2, 0, 1, 1), Turned(b, 1, 2, 0, 0)));
                break;
            }
            case PictureKind.Length: result = Length(In(0), node.Variant + 2); break;
            case PictureKind.Normalize:
            {
                // A quarter of the vector: its length is below the limit of a register even if every channel is at it. A length of 0 gives 0.
                var quarter = Step(PixelStepKind.Multiply, In(0), Splat(.25f));
                result = Step(PixelStepKind.Divide, quarter, Length(quarter, node.Variant + 2));
                if (node.Variant < 2) result = Pick(result, result, node.Variant == 0 ? null : result, [0, 1, node.Variant == 0 ? -1 : 2, -1], [0, 0, 0, 1]);
                break;
            }
            case PictureKind.Mask: result = Step(PixelStepKind.Swizzle, In(0), Row(V(0), V(1), V(2), V(3))); break;
            case PictureKind.Break: result = Lanes(In(0), output); break;
            case PictureKind.DistanceToLines:
                result = Step(PixelStepKind.Lines, In(0), table: _tables.Rows(PictureLineTable.Rows(node.Strips, node.Variant == 1, node.Values[0])), variant: node.Variant);
                // The last output has all four distances in one value.
                if (output < LineStripsParameter.Sets) result = Lanes(result, output);
                break;
            case PictureKind.LastPicture:
            {
                const int numberOutput = 5;
                var last = node.Last ?? throw new InvalidDataException($"'{node.Name}' is not in a Repeat, so there is no last picture. Turn on Repeat on the Result of this texture.");
                // The first output has all channels, the next four have one each.
                if (last.Held is null)
                {
                    if (output == numberOutput) { result = Splat(last.Number); break; }
                    if (last.InStart) throw new InvalidDataException($"'{node.Name}' belongs to Start of the Result, and there is no last picture before the first step. Only its Number can be read there.");
                    if (node.Inputs.Any(input => input > 0))
                        throw new InvalidDataException($"'{node.Name}' has a wire and belongs to Next of the Result. While the steps run it reads whole cells of its own picture: take the wire away, and choose the cell with Cells right and Cells up.");
                    result = Step(PixelStepKind.LastPicture, Row(node.Values[0], last.Up(node.Values[1])));
                    if (output > 0) result = Lanes(result, output - 1);
                    break;
                }
                var held = last.Held;
                var which = held.Pictures == 1 || node.Inputs[1] <= 0 ? null
                    : Step(PixelStepKind.Clamp, Step(PixelStepKind.Round, Lanes(In(1), 0)), Splat(0), Splat(held.Pictures - 1));
                if (output == numberOutput) { result = which ?? Splat(0); break; }
                var (places, lines, weights) = held.Cells.SixFold ? SixFoldCells() : SquareCells();
                if (output > 0) result = Channel(output - 1);
                else result = Step(PixelStepKind.Compose, Channel(0), Channel(1), Channel(2), Channel(3));
                break;

                // The number of a cell within its line, for up to four cells, their lines (null: the first), and how much each counts (null: one cell).
                (IrInstruction Places, IrInstruction? Lines, IrInstruction? Weights) SquareCells()
                {
                    float size = held.Cells.Cells, right = node.Values[0], up = node.Values[1];
                    var at = Step(PixelStepKind.Add, In(0), Row(right / size, -up / size));
                    if (!held.Cells.KeepsStart) at = Step(PixelStepKind.Frac, at);
                    at = Step(PixelStepKind.Multiply, at, Row(size, size));
                    IrInstruction x, y;
                    IrInstruction? weight = null;
                    if (node.Variant == 1)
                    {
                        at = Step(PixelStepKind.Clamp, Step(PixelStepKind.Floor, at), Splat(0), Splat(size - 1));
                        (x, y) = (Lanes(at, 0), Lanes(at, 1));
                    }
                    else
                    {
                        at = Step(PixelStepKind.Subtract, at, Splat(.5f));
                        var corner = Step(PixelStepKind.Floor, at);
                        var part = Step(PixelStepKind.Subtract, at, corner);
                        IrInstruction Wrapped(IrInstruction cell) => held.Cells.KeepsStart ? Step(PixelStepKind.Clamp, cell, Splat(0), Splat(size - 1))
                            : Step(PixelStepKind.Subtract, Step(PixelStepKind.Add, cell, Step(PixelStepKind.Multiply, Step(PixelStepKind.Less, cell, Splat(0)), Splat(size))),
                                Step(PixelStepKind.Multiply, Step(PixelStepKind.Less, Splat(size - 1), cell), Splat(size)));
                        x = Wrapped(Step(PixelStepKind.Add, Lanes(corner, 0), Row(0, 1, 0, 1)));
                        y = Wrapped(Step(PixelStepKind.Add, Lanes(corner, 1), Row(0, 0, 1, 1)));
                        weight = Step(PixelStepKind.Multiply, Step(PixelStepKind.Abs, Step(PixelStepKind.Subtract, Row(1, 0, 1, 0), Lanes(part, 0))),
                            Step(PixelStepKind.Abs, Step(PixelStepKind.Subtract, Row(1, 1, 0, 0), Lanes(part, 1))));
                    }
                    return (x, which is null ? y : Step(PixelStepKind.Add, y, Step(PixelStepKind.Multiply, which, Splat(size))), weight);
                }

                (IrInstruction Places, IrInstruction? Lines, IrInstruction? Weights) SixFoldCells()
                {
                    // Steps along two axes 60 degrees apart, from the middle.
                    const float height = .866025404f;
                    float size = held.Cells.Cells, right = node.Values[0], up = node.Values[1];
                    var y = Step(PixelStepKind.Linear, In(0), Row(0, -2 * size / height, size / height + up));
                    var x = Step(PixelStepKind.Linear, In(0), Row(2 * size, size / height, -size - .5f * size / height + right));
                    IrInstruction? weight = null;
                    if (node.Variant == 1)
                    {
                        // Rounded along all three axes; the one that was moved the most follows from the others.
                        var z = Step(PixelStepKind.Subtract, Splat(0), Step(PixelStepKind.Add, x, y));
                        var all = Pick(x, y, z, [0, 0, 0, -1]);
                        var cell = Step(PixelStepKind.Round, all);
                        var moved = Step(PixelStepKind.Abs, Step(PixelStepKind.Subtract, cell, all));
                        var tooMuch = Step(PixelStepKind.Linear, cell, Pick(Row(1, 1), Row(1, 1), cell, [0, 1, 2, -1]));
                        var first = Step(PixelStepKind.Multiply, Step(PixelStepKind.Less, Lanes(moved, 1), Lanes(moved, 0)), Step(PixelStepKind.Less, Lanes(moved, 2), Lanes(moved, 0)));
                        var second = Step(PixelStepKind.Multiply, Step(PixelStepKind.Subtract, Splat(1), first), Step(PixelStepKind.Less, Lanes(moved, 2), Lanes(moved, 1)));
                        x = Step(PixelStepKind.Subtract, Lanes(cell, 0), Step(PixelStepKind.Multiply, tooMuch, first));
                        y = Step(PixelStepKind.Subtract, Lanes(cell, 1), Step(PixelStepKind.Multiply, tooMuch, second));
                    }
                    else
                    {
                        // The triangle of three cells around the place.
                        var at = Pick(x, y, null, [0, 0, -1, -1]);
                        var corner = Step(PixelStepKind.Floor, at);
                        var part = Step(PixelStepKind.Subtract, at, corner);
                        var sum = Step(PixelStepKind.Linear, part, Row(1, 1));
                        var far = Step(PixelStepKind.Subtract, Splat(1), Step(PixelStepKind.Less, sum, Splat(1)));
                        var beside = Step(PixelStepKind.Lerp, part, Step(PixelStepKind.Subtract, Splat(1), Step(PixelStepKind.Swizzle, part, Row(1, 0, 2, 3))), far);
                        weight = Pick(Step(PixelStepKind.Abs, Step(PixelStepKind.Subtract, Splat(1), sum)), beside, beside, [0, 0, 1, -1]);
                        x = Step(PixelStepKind.Add, Lanes(corner, 0), Pick(far, far, null, [0, -1, -1, -1], [0, 1, 0, 0]));
                        y = Step(PixelStepKind.Add, Lanes(corner, 1), Pick(far, far, far, [0, -1, -1, -1], [0, 0, 1, 0]));
                    }
                    // Mirrored into the twelfth: the ring is the largest of the three distances, the place in it the smallest.
                    var (a, b, c) = (Step(PixelStepKind.Abs, x), Step(PixelStepKind.Abs, y), Step(PixelStepKind.Abs, Step(PixelStepKind.Add, x, y)));
                    var ring = Step(PixelStepKind.Min, Step(PixelStepKind.Max, Step(PixelStepKind.Max, a, b), c), Splat(size));
                    var place = Step(PixelStepKind.Min, Step(PixelStepKind.Min, Step(PixelStepKind.Min, a, b), c), Step(PixelStepKind.Floor, Step(PixelStepKind.Multiply, ring, Splat(.5f))));
                    var next = Step(PixelStepKind.Add, ring, Splat(1));
                    var number = Step(PixelStepKind.Add, Step(PixelStepKind.Floor, Step(PixelStepKind.Multiply, Step(PixelStepKind.Multiply, next, next), Splat(.25f))), place);
                    return (Step(PixelStepKind.Min, number, Splat(held.Kept - 1)), which, weight);
                }

                IrInstruction Channel(int lane)
                {
                    var channel = held.Channels[lane];
                    if (channel.Levels is null) return Splat(channel.Bias);
                    // A register holds no number above 65,504, so a curve has no more samples, and only whole lines.
                    var line = held.Cells.SixFold ? held.Kept : held.Cells.Cells;
                    var linesInOne = 65504 / line;
                    IrInstruction? value = null;
                    for (var firstLine = 0; firstLine * line < channel.Levels.Length; firstLine += linesInOne)
                    {
                        var position = lines is null ? places
                            : Step(PixelStepKind.Add, Step(PixelStepKind.Multiply, firstLine == 0 ? lines : Step(PixelStepKind.Subtract, lines, Splat(firstLine)), Splat(line)), places);
                        var read = Step(PixelStepKind.Curve, position, table: HeldTable(channel, firstLine * line, Math.Min(linesInOne * line, channel.Levels.Length - firstLine * line)));
                        value = value is null ? read : Step(PixelStepKind.Lerp, read, value, Step(PixelStepKind.Less, lines!, Splat(firstLine)));
                    }
                    if (weights is null) return Lanes(value!, 0);
                    // Linear has two products; the others come in as its third number.
                    var others = Step(PixelStepKind.Linear, Step(PixelStepKind.Swizzle, value!, Row(2, 3, 0, 1)), Pick(weights, weights, null, [2, 3, -1, -1]));
                    return Step(PixelStepKind.Linear, value!, Pick(weights, weights, others, [0, 1, 0, -1]));
                }
            }
            case PictureKind.Curve: result = Step(PixelStepKind.Curve, In(0), table: CurveTable(node.Curve ?? throw new InvalidDataException("A Curve has no curve."), node.Variant != 0)); break;
            case PictureKind.ColorRamp:
            {
                if (node.Keys.Length == 0) throw new InvalidDataException("A Color Ramp has no keys.");
                var keys = node.Keys.OrderBy(key => key.Position).ToArray();
                result = Step(PixelStepKind.ColorRamp, First(In(0)), table: _tables.Rows([new(keys.Length, 0, 0, 0), .. Packed(keys.Select(key => key.Position)), .. keys.Select(key => key.Color)]),
                    variant: node.Variant);
                break;
            }
            default: throw new InvalidDataException($"Unknown picture node {(int)node.Kind}.");
        }
        _asking.Result = result;
    }

    /// <summary>One lane of a constant row: a value of the node, which a wire may write, or a number. The default is the number 0.</summary>
    private readonly record struct Lane
    {
        private readonly int _fromOne;
        public Lane(float number) => Number = number;
        private Lane(int fromOne) => _fromOne = fromOne;
        public float Number { get; }
        /// <summary>The index of the node's value, or -1.</summary>
        public int Value => _fromOne - 1;
        public static Lane Of(int value) => new(value + 1);
        public static implicit operator Lane(float number) => new(number);
    }

    private static Lane V(int value) => Lane.Of(value);

    private static bool IsWired(PictureNode node, int value) => value / 4 < node.Wired.Length && (node.Wired[value / 4] >> value % 4 & 1) != 0;

    /// <summary>The lower edge of a smooth step. Edges at one place are a hard step at it; the shared Smoothstep gives 0 there.</summary>
    private static Lane Lower(PictureNode node, int lower, int upper) =>
        IsWired(node, lower) || IsWired(node, upper) || node.Values[lower] != node.Values[upper] ? V(lower)
            : node.Values[upper] - MathF.Max(1e-6f, MathF.Abs(node.Values[upper]) * 2.5e-7f);

    private int Table(PictureNode node, Lane[][] rows)
    {
        var wires = new List<PixelTables.Wire>();
        var numbers = new PixelRow[rows.Length];
        for (var offset = 0; offset < rows.Length; ++offset)
        {
            Lane At(int lane) => lane < rows[offset].Length ? rows[offset][lane] : 0;
            float Number(int lane) => At(lane) is { Value: >= 0 } value ? node.Values[value.Value] : At(lane).Number;
            numbers[offset] = new(Number(0), Number(1), Number(2), Number(3));
            for (var block = 0; block < node.Wired.Length; ++block)
            {
                int Component(int lane) => At(lane).Value is >= 0 and var value && value / 4 == block && IsWired(node, value) ? value % 4 : -1;
                var wire = new PixelTables.Wire(node.Id, block, offset, Component(0), Component(1), Component(2), Component(3));
                if (wire is not { X: -1, Y: -1, Z: -1, W: -1 }) wires.Add(wire);
            }
        }
        return _tables.Rows(numbers, [.. wires]);
    }

    private static IEnumerable<PixelRow> Packed(IEnumerable<float> numbers) =>
        numbers.Chunk(4).Select(row => new PixelRow(row[0], row.ElementAtOrDefault(1), row.ElementAtOrDefault(2), row.ElementAtOrDefault(3)));

    // Position n is the pixel n of the picture, row by row; the result is (rank + 0.5) / 4096.
    private int BlueTable()
    {
        var levels = _tables.Rows([.. Packed(BlueNoise.Ranks.Select(rank => (float)(rank + PixelProgram.CurveHolds)))]);
        return _tables.Rows([new(0, 256, 1f / (256 * BlueNoise.Count), .5f / BlueNoise.Count), new(BlueNoise.Count, 0, 0, 0)], links: [new(1, 1, levels)]);
    }

    // Position n is sample n.
    private int HeldTable(PictureChannel channel, int first, int count)
    {
        if (_heldTables.TryGetValue((channel, first), out var known)) return known;
        var levels = _tables.Rows([.. Packed(channel.Levels!.AsSpan(first, count).ToArray().Select(level => (float)level))]);
        return _heldTables[(channel, first)] = _tables.Rows([new(0, 256, channel.Unit / 256, channel.Bias), new(count, 0, 0, 0)], links: [new(1, 1, levels)]);
    }

    private int CurveTable(GpuCurveTable curve, bool repeat)
    {
        if (curve.Bits > 16) throw new InvalidDataException("A picture's curve has samples of at most 16 bits.");
        // Samples of 8 bits have the same unit rule, so their levels go in as they are.
        var levels = _tables.Rows([.. Packed(Enumerable.Range(0, curve.Samples).Select(index => (float)(curve.Level(index) + (curve.Holds(index) ? PixelProgram.CurveHolds : 0))))]);
        return _tables.Rows([new(curve.TimeMin, curve.StepsPerSecond, curve.Unit, curve.Bias), new(curve.Samples, 0, repeat ? 1 : 0, 0)],
            links: [new(1, 1, levels)]);
    }

    private PixelProgram Finish(IrInstruction output, int registers)
    {
        _picture.Finish(output);
        var program = _picture.Program;
        var before = PixelIr.Watch is null ? null : program.Copy();
        IrPasses.ShareTwins(program);
        IrPasses.RemoveUnread(program);
        // What the author's nodes ask for, before a pass finds that some of it is known.
        var owners = PixelIr.Steps(program).Select(step => _ids[step.Node]).ToHashSet();
        if (_optimise) PixelIrPasses.Simplify(_picture);
        IrListing.Listener?.Invoke(new("Picture", "", program, new PixelIrNames(_tables)));
        var form = new PixelSteps(_picture);
        var steps = new List<PixelProgramRegisters.Placed>();
        var (outputRegister, used) = (0, 1);
        if (form.Output >= 0)
        {
            var placed = PixelProgramRegisters.Reuse(form, registers);
            // Values must be computed again, so another order can be cheaper.
            if (placed is null && _optimise && _search) placed = PixelProgramRegisters.Search(form, registers, PixelProgram.MaximumRows / 2);
            (steps, outputRegister, used) = placed ?? PixelProgramRegisters.Place(form, registers, PixelProgram.MaximumRows / 2) ?? throw TooLarge(form, registers);
        }
        // The rows stand in the order in which the steps read them.
        var starts = new Dictionary<int, int>();
        var rows = new List<PixelRow>();
        var bindings = new List<PixelBinding>();
        int Start(int block)
        {
            if (starts.TryGetValue(block, out var known)) return known;
            var (own, wires, links) = _tables[block];
            var start = starts[block] = rows.Count;
            rows.AddRange(own);
            bindings.AddRange(wires.Select(wire => new PixelBinding(wire.Node, wire.Block, start + wire.Offset, wire.X, wire.Y, wire.Z, wire.W)));
            foreach (var link in links)
            {
                var at = Start(link.Block);
                var row = rows[start + link.Offset];
                rows[start + link.Offset] = new(link.Lane == 0 ? at : row.X, link.Lane == 1 ? at : row.Y, link.Lane == 2 ? at : row.Z, link.Lane == 3 ? at : row.W);
            }
            return start;
        }
        int Row(IrInstruction row) => -1 - Start(_picture.BlockOf(row));
        int Operand(IrInstruction? input, int register) => input is null ? PixelProgram.NoInput : register >= 0 ? register : Row(input);
        var result = new PixelStep[steps.Count];
        for (var at = 0; at < result.Length; ++at)
        {
            var (value, register, a, b, c, d) = steps[at];
            var step = form.Items[value].Call;
            result[at] = new(step.Kind, register, Operand(step.A, a), Operand(step.B, b), Operand(step.C, c), Operand(step.D, d),
                step.Table < 0 ? 0 : Start(step.Table), step.Variant);
        }
        if (form.Output < 0) outputRegister = Row(form.Result);
        if (before is not null) PixelIr.Watch?.Compiled(_owners.Values, before, program, [.. steps.Select((step, at) => (form.Items[step.Value], result[at]))]);
        var written = new PixelProgram(result, [.. rows], outputRegister, used, [.. bindings], Cost(form, steps, owners));
        return written.Rows <= PixelProgram.MaximumRows ? written
            : throw Limit($"The picture's program has {written.Rows} rows; a program can have {PixelProgram.MaximumRows}." +
                (_heldTables.Count == 0 ? "" : $" {_heldTables.Keys.Select(table => table.Channel).Distinct().Sum(channel => channel.Levels!.Length) / 4} of them keep what Last Picture reads: repeat with fewer cells or pictures, or read fewer of its channels.") + LimitRegistry.Cite("pixel-program-rows"), null);
    }

    private static InvalidDataException Limit(string message, PictureNode? node) => new(message) { Data = { [LimitKey] = node?.Id ?? Guid.Empty } };
    private const string LimitKey = "LiberaFx.PictureLimit";

    /// <summary>Whether <paramref name="error"/> says that a picture is too large, and the node it names to be changed.</summary>
    public static bool IsLimit(InvalidDataException error, out Guid? node)
    {
        node = error.Data[LimitKey] is Guid id && id != Guid.Empty ? id : null;
        return error.Data.Contains(LimitKey);
    }

    // Names the node to make a texture: then the rest is one step, and it needs one register.
    private InvalidDataException TooLarge(PixelSteps steps, int registers)
    {
        var output = steps.Output;
        var need = PixelProgramRegisters.Needs(steps);
        // The first value that cannot be made even if nothing is shared; what it reads can. Without one the program became too long.
        var at = Array.FindIndex(need, registersNeeded => registersNeeded > registers - 1);
        var textures = TextureNodes(_nodes);
        var weight = new double[output + 1];
        for (var value = 1; value <= output; ++value)
        {
            weight[value] = Math.Min(steps.Weight(value) + steps.Sources(value).Sum(source => weight[source]), 1e300);
        }
        var parts = (at > 0 ? steps.Sources(at) : Enumerable.Range(1, output - 1)).Where(value => value != PixelSteps.Uv && Owner(value) is { } owner && textures.Contains(owner.Id)).ToArray();
        var part = parts.Length == 0 ? null : Owner(parts.MaxBy(value => at > 0 ? need[value] : weight[value]));
        return Limit($"The picture needs more than {registers} values at one time{(at > 0 ? $", at '{Owner(at)?.Name}'" : "")}. " +
            $"Make {(part is null ? "a part of it" : $"'{part.Name}'")} a texture.", part ?? (at > 0 ? Owner(at) : null));

        PictureNode? Owner(int value) => _nodes.FirstOrDefault(node => node.Id == _ids[steps.Items[value].Node]);
    }

    // The nodes that do not read the particle, the scene or a texture, not even through others.
    private static HashSet<Guid> TextureNodes(IReadOnlyList<PictureNode> nodes)
    {
        var not = new bool[nodes.Count];
        // An input may stand after its reader, so go on until nothing changes.
        for (var changed = true; changed;)
        {
            changed = false;
            for (var index = 0; index < not.Length; ++index)
                if (!not[index] && (nodes[index].Kind == PictureKind.BendNormal || ProceduralResourceSchema.IsMaterialOnly((uint)nodes[index].Kind) || nodes[index].Inputs.Any(input => input > 0 && not[(int)PixelSource.Row((uint)input) - 1])))
                    not[index] = changed = true;
        }
        return [.. nodes.Where((_, index) => !not[index]).Select(node => node.Id)];
    }

    /// <summary>Why a picture is too large, or null. Quicker than compiling it: a program that fits at once is not made better.</summary>
    public static InvalidDataException? TooLarge(string kind, ProceduralRecipe recipe, GraphNodeSnapshot node, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        var lowered = ProceduralResourceSchema.WithOutputChannels(recipe);
        var nodes = Nodes(lowered, node, Wired(node, incoming));
        InvalidDataException? refused = null;
        foreach (var search in new[] { false, true })
        {
            var compiler = new PixelProgramCompiler(nodes, true) { _search = search };
            try
            {
                compiler.Finish(compiler.Ask((int)lowered.OutputRegister), kind == "ProceduralTexture" ? PixelProgram.BakeRegisters : PixelProgram.MaximumRegisters);
                return null;
            }
            catch (InvalidDataException error) when (IsLimit(error, out _)) { refused = error; }
        }
        return refused;
    }

    // How many nodes are tried as a texture, and how much of the cost one must save to be named.
    internal const int TriedTextures = 16;
    internal const double SavesEnough = .2;

    /// <inheritdoc cref="TextureFor(IReadOnlyList{PictureNode}, int, PixelProgramCost, int)"/>
    public static (Guid Node, double Calculations)? TextureFor(ProceduralRecipe recipe, GraphNodeSnapshot node, ILookup<Guid, GraphConnectionSnapshot> incoming, PixelProgramCost cost)
    {
        var lowered = ProceduralResourceSchema.WithOutputChannels(recipe);
        return TextureFor(Nodes(lowered, node, Wired(node, incoming)), (int)lowered.OutputRegister, cost);
    }

    /// <summary>
    /// The node of a material that saves the most as a texture, and the calculations of the picture then; null if none saves a fifth.
    /// It is tried, not reckoned: a texture gives registers back, so other values need not be computed again.
    /// </summary>
    public static (Guid Node, double Calculations)? TextureFor(IReadOnlyList<PictureNode> nodes, int output, PixelProgramCost cost, int registers = PixelProgram.MaximumRegisters)
    {
        PixelProgramCost? With(int texture, bool search)
        {
            var changed = nodes.ToArray();
            changed[texture] = new PictureNode(nodes[texture].Id, PictureKind.TextureSample, [0], new float[12]);
            var compiler = new PixelProgramCompiler(changed, true) { _search = search };
            try { return compiler.Finish(compiler.Ask(output), registers).Cost; }
            catch (InvalidDataException error) when (IsLimit(error, out _)) { return null; }
        }
        double Below(int node)
        {
            var (weight, open, seen) = (0.0, new Stack<int>([node]), new HashSet<int> { node });
            while (open.TryPop(out var at))
            {
                weight += cost.Nodes.GetValueOrDefault(nodes[at].Id)?.Calculations ?? 0;
                foreach (var source in nodes[at].Inputs) if (source > 0 && (int)PixelSource.Row((uint)source) - 1 is var row && seen.Add(row)) open.Push(row);
            }
            return weight;
        }
        var textures = TextureNodes(nodes);
        var tried = Enumerable.Range(0, nodes.Count).Where(node => node != (int)PixelSource.Row((uint)output) - 1 && textures.Contains(nodes[node].Id) && cost.Nodes.ContainsKey(nodes[node].Id))
            .Select(node => (Node: node, Weight: Below(node))).OrderByDescending(node => node.Weight).ThenBy(node => node.Node).Take(TriedTextures)
            .Select(node => (node.Node, Weight: With(node.Node, false)?.Calculations ?? double.PositiveInfinity)).ToArray();
        if (tried.Length == 0) return null;
        var best = tried.MinBy(node => node.Weight).Node;
        return With(best, true) is { } found && found.Calculations <= cost.Calculations * (1 - SavesEnough) ? (nodes[best].Id, found.Calculations) : null;
    }

    private static bool CanBecomeTexture(PixelStepKind kind) => kind is < PixelStepKind.Particle or > PixelStepKind.CameraFade and not (PixelStepKind.PixelSize or PixelStepKind.TextureSample or PixelStepKind.ExposureCompensation or PixelStepKind.Fresnel or PixelStepKind.SurfaceNormal or PixelStepKind.BendNormal);

    // A wired speed may move at any time.
    private bool Moves(in PixelCall step) => step.Kind == PixelStepKind.Time || step is { Kind: PixelStepKind.ScrollUv, B: var speed } && speed!.Row is not ({ Z: <= 0 } or { X: 0, Y: 0 });

    private PixelProgramCost Cost(PixelSteps form, List<PixelProgramRegisters.Placed> steps, HashSet<Guid> owners)
    {
        var weights = new Dictionary<Guid, double>();
        var made = new HashSet<int>();
        var (total, again, noises, reads, texture, time) = (0.0, 0.0, 0L, 0L, true, false);
        foreach (var placed in steps)
        {
            var step = form.Items[placed.Value];
            var weight = PixelStepWeights.Count(step, form.Tables);
            total += weight;
            weights[_ids[step.Node]] = weights.GetValueOrDefault(_ids[step.Node]) + weight;
            if (!made.Add(placed.Value)) again += weight;
            if (PixelStepWeights.IsNoise(step.Kind)) ++noises;
            if (step.Kind is PixelStepKind.TextureSample or PixelStepKind.LastPicture) ++reads;
            texture &= CanBecomeTexture(step.Kind);
            time |= Moves(step.Call);
        }
        return new(steps.Count, noises, reads, total, texture, time,
            _runs.Where(run => owners.Contains(run.Key)).ToDictionary(run => run.Key, run => new PixelNodeCost(run.Value.Runs, weights.GetValueOrDefault(run.Key), run.Value.AskedBy)),
            again);
    }
}

/// <summary>
/// What a step is worth to the compiler when it chooses the values to compute again; one Perlin noise is 1. Shader instructions
/// (docs/design/procedural-textures-2.md section 3). What the author reads is <see cref="Count"/>.
/// </summary>
internal static class PixelStepWeights
{
    private const double Simple = .05;
    private static readonly double[] Noises = [.3, .8, 1, 1, 2.2, 2.2, 2.2, 3, 11, 1, 1, 1];

    public static bool IsNoise(PixelStepKind kind) => kind is PixelStepKind.Noise or PixelStepKind.Curl;

    /// <summary>The calculations of a step as the author is told them: one, and for a noise as many more as it is layers of Perlin noise.</summary>
    public static double Count(IrInstruction step, PixelTables tables) => 1 + (IsNoise(step.Kind) ? Of(step, tables) : 0);

    public static double Of(IrInstruction step, PixelTables tables) => step.Kind switch
    {
        PixelStepKind.Noise => Noises[step.Variant] * (step.Variant >= 9 ? Octaves(step, tables) : 1),
        PixelStepKind.Curl => 4 * Octaves(step, tables),
        PixelStepKind.Curve or PixelStepKind.ColorRamp or PixelStepKind.SpriteFlipbook or PixelStepKind.TextureSample => .2,
        PixelStepKind.Tiles => .6,
        PixelStepKind.Shape => .8,
        PixelStepKind.Edge or PixelStepKind.PolarUv or PixelStepKind.Fresnel or PixelStepKind.SurfaceNormal => .3,
        PixelStepKind.BendNormal => .5,
        // The pieces that a pixel tests on average.
        PixelStepKind.Lines => .3 + Simple * tables[step.Table].Rows[0].W / Math.Pow(tables[step.Table].Rows[0].X, 2),
        _ => Simple
    };

    // A wired number of octaves is counted as it is saved.
    private static double Octaves(IrInstruction step, PixelTables tables) =>
        step.Input(2) is not { IsStep: false } row ? 4 : Math.Max(1, row.Row?.X ?? tables[(int)row.Words![0]].Rows[0].X);
}
