using System.Text.Json;
using LiberaFx.Services.Project;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #476 CpuScanDome: points on a large ball, near ones joined by lines. It opens around the viewer, sways like something alive, and goes
// after a time, or when the game ends the effect.
//   Attribute Graph  A ball whose points a Noise has moved, pushed back onto the ball: triangles of uneven size.
//   Topology         Spatial joins near points once, where they rest. Nothing joins or parts them afterwards.
//   Drawing          Lines (a Direct Ribbon) and joints (one particle for each point) move every point with the same nodes: a function
//                    of the place of rest and of the time. So all lines of a joint stay together, and no line comes or goes.
//   The end          One number of the Effect Graph, Gone: 0 while the dome is open, then up to 1. The materials take the light away with it, the
//                    Draw Matrix grows the dome a little, and it is the Age of the joints. So no point needs a long life: the Age stands at 0
//                    as long as the dome stays, and when the joints are over, the effect is.
// Gaps and running lights are in the material of the lines.
public static partial class ParticleSamples
{
    public const string ScanDomeName = "CpuScanDome", ScanDomeExtra = "Extra Seconds", ScanDomeStay = "Stay Until Finished";
    private const string DomePoints = "Dome", DomeLines = "Net";
    private const uint DomeSidePoints = 12;
    private const float DomeTurn = 120;
    private const double DomeRadius = 12, DomeOpenSeconds = 5, DomeGoesSeconds = 2, DomeLineWidth = .07, DomeRepeat = 1.6;
    // Only the links with running lights are drawn in the whole width; the line itself ends at .36 of it.
    private const float DomeNarrow = .4f;
    private const int DomeDots = 16; // places for a light on one repeat

    private static GraphSnapshot ScanDome()
    {
        var root = new Builder();
        root.Comment("CpuScanDome · a dome of points joined by lines that opens around the player (#476)\n" +
            "The Attribute Graph makes about 1,000 points on a ball of 12 m. The Topology Graph joins near points once, where they rest, so no line comes or goes. A Direct Ribbon draws the lines and one CPU particle for each point draws the joints. Open the two Render Graphs: the blocks Opens and Sways are the same in both, and must stay the same, or the lines leave their joints. Gaps and running lights are in Line material. Change the radius in the Procedural Model, the length of the lines in Spatial.\n" +
            "It lasts 7 seconds. Two Input Properties change that. Extra Seconds keeps it open longer. Stay Until Finished lets it sway without end: turn it off, or call Finish, and it goes dark in 2 seconds and the effect is over. Stop takes it away at once. To see this here, set their Preview Value.\n" +
            "プレイヤーのまわりに広がる、点と線のドームです。Attribute Graph が 12 m の球の上に約 1,000 個の点を作り、Topology Graph が、休む場所で近い点どうしを一度だけつなぎます。だから途中で線が現れたり消えたりしません。線は Direct Ribbon が、結び目は点ごとに 1 個の CPU パーティクルが描きます。2 つの Render Graph の Opens と Sways のブロックは同じ中身です。片方だけ変えると、線が結び目から離れます。すき間と走る光は Line material にあります。半径は Procedural Model で、線の長さは Spatial で変えます。\n" +
            "長さは 7 秒です。2 つの Input Property で変えられます。Extra Seconds は開いている時間を延ばします。Stay Until Finished をオンにすると、ずっと漂い続けます。オフに戻すか、ゲームが Finish を呼ぶと、2 秒で暗くなって終わります。Stop はその場ですぐに消します。ここで試すときは Preview Value を設定してください。");
        var gone = DomeGone(root);
        root.Block("Drawing", "Both renderers get the same Draw Matrix and the same Gone.\n2 つのレンダラーに、同じ Draw Matrix と同じ Gone を渡します。");
        var grows = root.Add("Mad", "Grows as it goes", ("b", "float", .05), ("c", "float", 1d));
        root.Wire(gone, grows, "a", "value");
        var size3 = root.Add("ScalarToVector3", "Size ×3");
        root.Wire(grows, size3, "a", "value");
        var matrix = root.Add("Transform", "At the owner");
        root.Wire(size3, matrix, "scale");
        root.Wire(root.Add(OwnerMatrixLowering.KindName, "Owner Matrix"), matrix, "parent", "value");

        var lines = root.DirectRibbon("Lines", (TopologyLayer.DrawParameter, "string", DomeLines), ("width", "float", DomeLineWidth),
            ("uvMode", "enum:864fea49-8719-4c36-a7d1-1f3000000e01", 1), ("repeatLength", "float", DomeRepeat));
        var lineMaterial = root.AddProcedural("ProceduralMaterial", "Material of the lines", DomeLineMaterial(out var lineGone));
        root.WireRibbon(lineMaterial, lines);
        root.Wire(gone, lineMaterial, MaterialPin(lineMaterial, lineGone, 0), "value");
        root.Wire(matrix, lines, "drawMatrix", "value");
        root.Change(lines, node => node with { ChildGraph = WithDrawing(node.ChildGraph!, RibbonRendererSchema.CpuKindName, DomeDrawing.Lines) });

        var spawn = new FireStage(update: false);
        var place = spawn.G.Add("PointSetSample", "Point i of the dome", ("pointSet", "string", DomePoints), ("domain", "string", "vertex"));
        spawn.G.Wire(spawn.G.Add("CpuParticleId", "Particle ID"), place, "index", "value");
        var read = spawn.G.Add("PointSetRead", "Its place of rest");
        spawn.G.Wire(place, read, "location", "location");
        spawn.Set("position", read, "Position");
        Looks(spawn, life: DomeGoesSeconds, size: [.3, .3], color: [1, 1, 1, 1]);
        var update = new FireStage(update: true);
        var end = update.G.Add("CpuParticleInputFloat", "Gone");
        var age = update.G.Add("Multiply", "Age: 0 while the dome stays", ("b", "float", DomeGoesSeconds));
        update.G.Wire(end, age, "a");
        update.Set("age", age, null);
        var jointMaterial = FireMaterial(root, "Material of the joints", DomeJointMaterial(out var jointGone));
        root.Wire(gone, jointMaterial, MaterialPin(jointMaterial, jointGone, 0), "value");
        var joints = FireSystem(root, "Joints", 4096, OnePerPoint(DomePoints), spawn, update, jointMaterial);
        root.Wire(gone, joints, CpuParticleSchema.PortId(end), "value");
        root.Change(joints, node => node with { ChildGraph = WithDrawing(node.ChildGraph!, "CpuParticleSpriteDraw", DomeDrawing.Joints) });
        // The points are given in the dome's own space, as those of the lines are; the matrix places both when they are drawn.
        root.Wire(matrix, joints, "drawMatrix", "value");

        var attributes = new Builder();
        // Six square nets that share no point: a side of a cube keeps its outer points half a step from the edge, and the ball under it
        // gives each side its sixth. (The Box has every edge and corner two or three times, so its lines were drawn as often.)
        const uint aroundOrigin = 3, inACircle = 7;
        const float step = 2f / DomeSidePoints;
        static float[] Moved(float z = 0, float x = 0, float y = 0, float turn = 0) => Sixteen(0, 0, z, x, y, turn, 1, 1, 1);
        var ball = attributes.AddProcedural("ProceduralModel", "Uneven ball", new ProceduralRecipe
        {
            Shape = 14, Size = [2 - step, 2 - step, 2 - step], SegmentsU = DomeSidePoints - 1, SegmentsV = DomeSidePoints - 1, Modifiers =
            [
                new() { Kind = 8, Name = "A side of a cube", Flags = aroundOrigin, Values = Moved(z: 1, turn: 45) },
                new() { Kind = 8, Name = "The corner up", Flags = aroundOrigin, Values = Moved(x: 35.264389f) },
                new() { Kind = 10, Name = "Three sides", Axis = 1, Count = 3, Flags = inACircle, Values = Sixteen(0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 360) },
                new() { Kind = 10, Name = "And the other three", Axis = 0, Count = 2, Flags = inACircle, Values = Sixteen(0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 360) },
                new() { Kind = 6, Name = "A ball", Flags = aroundOrigin, Values = Sixteen(1, (float)DomeRadius) },
                new() { Kind = 5, Name = "Points out of their rows", Flags = aroundOrigin, Seed = 5, Count = 1, Values = Sixteen(1.25f, .8f, 0, 0, .5f) },
                new() { Kind = 6, Name = "Back onto the ball", Flags = aroundOrigin, Values = Sixteen(1, (float)DomeRadius) },
                new() { Kind = 8, Name = "Turned to its best side", Flags = aroundOrigin, Values = Moved(y: DomeTurn) }
            ]
        });
        attributes.Wire(ball, attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", DomePoints)), "model", "value");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);

        var topology = new Builder();
        var source = topology.Add("TopologySource", DomePoints, (TopologyLayer.SourceParameter, "string", DomePoints));
        var near = topology.Add("TopologySpatial", "Near points, where they rest", ("radius", "float", 3.2), ("maxNeighbors", "int", 6));
        topology.Wire(source, near, TopologyLayer.DrawPort);
        topology.Wire(near, topology.Add("TopologyOutput", DomeLines, (TopologyLayer.OutputParameter, "string", DomeLines)), TopologyLayer.DrawPort);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return WithChild(graph, layer.Id, topology.Graph);
    }

    // The one number that ends the dome: 0 while it stays, 1 when it is gone.
    private static Guid DomeGone(Builder root)
    {
        const string valueType = "enum:1e309707-1fa0-4d38-aed9-42d000000001";
        root.Block("How long it stays", "When the time is over, the effect enters the phase End. With Stay Until Finished on, it does not.\n時間が来ると、フェーズが End に変わります。Stay Until Finished がオンの間は変わりません。");
        // A property that the game does not set is 0, so the usual time is in the graph and the property adds to it.
        var extra = root.Add("InputProperty", ScanDomeExtra, ("name", "string", ScanDomeExtra), ("valueType", valueType, 0));
        var stay = root.Add("InputProperty", ScanDomeStay, ("name", "string", ScanDomeStay), ("valueType", valueType, 6));
        var longer = root.Add("Add", "Seconds that it stays", ("b", "float", DomeOpenSeconds));
        root.Wire(extra, longer, "a", "value");
        var over = root.Add("Subtract", "Seconds over the time");
        root.Wire(root.Add("Time", "Time"), over, "a");
        root.Wire(longer, over, "b");
        var may = root.Add("Select", "Not while it shall stay", ("inputCount", "int", 2), ("in1", "float", -1d));
        root.Wire(stay, may, "index", "value");
        root.Wire(over, may, "in0");
        var now = root.Add("Compare", "The time is over", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 4));
        root.Wire(may, now, "a", "value");
        root.Wire(now, root.Add("EnterEnd", "Enter End"), "signal", "event");

        root.Block("Gone", "0 while the dome is open. In the phase End it runs to 1 in 2 seconds; when the game calls Finish, Finish State does the same.\n開いている間は 0 です。フェーズが End になると 2 秒で 1 まで進みます。ゲームが Finish を呼んだときは、Finish State が同じように進めます。");
        var since = root.Add("Multiply", "Way in the phase End", ("b", "float", 1 / DomeGoesSeconds));
        root.Wire(root.Add("PhaseTime", "Phase Time"), since, "a");
        var phase = root.Add($"EnumSelectFloat_{LifecyclePhaseType:N}", "Only in End");
        root.Wire(root.Add("CurrentPhase", "Current Phase"), phase, "selector", "phase");
        root.Wire(since, phase, GraphEnumBranchSchema.CasePortId(2));
        var either = root.Add("Max", "The time or Finish");
        root.Wire(phase, either, "a");
        root.Wire(root.Add("FinishState", "Finish State"), either, "b", "progress");
        var gone = root.Add("Saturate", "Gone, 0 to 1");
        root.Wire(either, gone, "a", "value");
        return gone;
    }
    private static readonly Guid LifecyclePhaseType = Guid.Parse("4a94e882-39e8-4efb-92c7-180000000030");

    // The light of a net that goes dark patch by patch, 1 to 0: `early` (.5 to 1) says which patch is late. `gone` is a pin of the material.
    private static uint DomeFade(Func<uint, string, uint, uint, float[], uint> add, List<ProceduralPixelOperation> steps, uint early, out Guid gone)
    {
        var number = add(4, "Gone", add(1, "One", 0, 0, [1, 1, 1, 1]), 0, [0, 0]);
        steps[(int)number - 1] = steps[(int)number - 1] with { Exposed = 1 };
        gone = steps[(int)number - 1].Id;
        return add(25, "What is left", add(26, "Gone here", add(19, "Later patches", number, add(4, "Begins at", early, 0, [.8f, -.4f]), []), 0, [0, .475f]), 0, []);
    }

    private static float[] Sixteen(params float[] values) => [.. values, .. new float[16 - values.Length]];

    private static GraphSnapshot WithDrawing(GraphSnapshot graph, string card, Func<GraphSnapshot, GraphSnapshot> draw) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Kind == GraphNodeDefinition.All.Single(item => item.TypeName == card).Kind ? node with { ChildGraph = draw(node.ChildGraph!) } : node)]
    };

    // The material of a line, over its repeat (U) and across it (V). The ribbon's color brings numbers, not a color: red is a random
    // value of the link, green the light, blue the part of the width that is drawn, alpha the patch; so the material takes the color out again at the end.
    private static (ProceduralRecipe, PictureSteps) DomeLineMaterial(out Guid gone)
    {
        var steps = new List<ProceduralPixelOperation>();
        var blocks = new PictureSteps(0);
        uint Add(uint kind, string name, uint a = 0, uint b = 0, params float[] values)
        {
            steps.Add(Called(name, Pixel(kind, a, b, values)));
            return (uint)steps.Count;
        }
        uint Grey(float value) => Add(1, "Number", 0, 0, value, value, value, value);
        uint Times(string name, uint a, uint b) => Add(18, name, a, b);
        uint Fall(string name, uint a, float low, float high) => Add(25, name, Add(26, name + ": edge", a, 0, low, high));
        blocks.Block(steps.Count, "Line", "A thin line with fine gaps, other gaps for every link.\n細い線です。リンクごとに違う、細かい切れ目があります。");
        var data = Add(37, "Numbers of the link");
        uint one = Add(28, "Random 1", data, 0, 0), light = Add(28, "Light", data, 0, 1), part = Add(28, "Part of the width", data, 0, 2);
        var along = Add(4, "Along the line", 0, 0, 1, 0);
        var across = Add(4, "Across the line, -1 to 1", 0, 0, 0, 2, -1);
        var some = Add(ProceduralResourceSchema.StepKind, "Only on some links", part, Grey(.7f));
        var line = Fall("Thin line", Times("Away from the middle", Add(63, "Across, on one side", across), part), .08f, .36f);
        var noise = Add(ProceduralResourceSchema.NoiseKind, "Uneven pieces", 0, one, 34, 1, 0, 0, 1, .5f);
        steps[^1] = steps[^1] with { Mode = 1, Stretch = true };
        var cut = Times("Line with gaps", line, Add(26, "Fine gaps", noise, 0, .13f, .22f));

        blocks.Block(steps.Count, "Rows of lights", "Five small lights in a row run along some of the links.\n一部のリンクの上を、5 つ並んだ小さな光が走ります。");
        // Lights run along: the pattern moves by the time, each link has its own start.
        var run = Add(65, "Place in the pattern", Add(19, "Runs", Add(17, "Own start", along, Times("Start", one, Grey(7.3f))), Times("Speed", Add(2, "Time"), Grey(.62f))));
        var cell = Add(65, "Place in the cell", Times("Cells", run, Grey(DomeDots)));
        var side = (float)(DomeRepeat / DomeDots / (DomeLineWidth / 2));
        var dot = Fall("Round light", Add(ProceduralResourceSchema.LengthKind, "From its middle", Add(40, "As a place", Add(4, "Along the cell", cell, 0, side, 0, -side / 2), across)), .3f, .9f);
        const float row = 5f / DomeDots;
        var group = Add(25, "Five in a row", Add(ProceduralResourceSchema.StepKind, "After the row", run, Grey(row)));
        var strength = Add(4, "The first is the brightest", run, 0, .8f / row, 0, .2f);
        var lights = Times("Rows of lights", Times("Row", dot, group), Times("Strength", strength, some));

        blocks.Block(steps.Count, "Color, and going dark", "Change the two colors here. Gone, from the effect, takes the light away patch by patch.\n2 つの色はここで変えます。エフェクトから来る Gone が、場所ごとに光を消します。");
        var color = Add(17, "Both", Times("Line color", cut, Add(1, "Color of the line", 0, 0, .035f, .21f, .30f, 1)), Times("Light color", lights, Add(1, "Color of the lights", 0, 0, 2.6f, 1.15f, .32f, 1)));
        var late = Add(28, "Which patch", data, 0, 3);
        var lit = Times("With the light", Times("Goes dark", color, DomeFade(Add, steps, late, out gone)), light);
        var result = Add(ProceduralResourceSchema.DivideKind, "Without the numbers", lit, Times("The numbers", data, late));
        return (ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Operations = [.. steps], OutputRegister = result, Blend = "additive", DoubleSided = true,
            OutputChannels = [new() { Register = result, Channel = 0 }, new() { Register = result, Channel = 1 }, new() { Register = result, Channel = 2 }, new() { Constant = 1 }]
        }, blocks);
    }

    // A small light, a weak glow, and on some of the joints a thin square standing on its corner.
    private static ProceduralRecipe DomeJointMaterial(out Guid gone)
    {
        var steps = new List<ProceduralPixelOperation>();
        uint Add(uint kind, string name, uint a = 0, uint b = 0, params float[] values)
        {
            steps.Add(Called(name, Pixel(kind, a, b, values)));
            return (uint)steps.Count;
        }
        uint Grey(float value) => Add(1, "Number", 0, 0, value, value, value, value);
        var away = Add(5, "Distance from the middle", 0, 0, .5f, .5f, 2);
        var core = Add(25, "Small light", Add(26, "Its edge", away, 0, .05f, .24f));
        var glow = Add(18, "Weak glow", Add(23, "Soft", Add(24, "None in the corners", Add(25, "To the rim", away)), 0, 3), Grey(.10f));
        Add(ProceduralResourceSchema.ShapeKind, "Square on its corner", 0, 0, .5f, .5f, .36f, 45, 4, .45f, 0, 0, .02f, .05f);
        var mark = Add(18, "On some joints", PixelSource.Of((uint)steps.Count, 1), Add(ProceduralResourceSchema.StepKind, "Which", Add(36, "Particle Seed"), Grey(.55f)));
        var sum = Add(17, "All", Add(17, "Light and glow", Add(18, "Bright", core, Grey(1.5f)), glow), Add(18, "Weaker mark", mark, Grey(.32f)));
        var near = Add(18, "Not right before the camera", sum, Add(ProceduralResourceSchema.CameraFadeKind, "Far enough", 0, 0, .8f, 1.8f));
        var late = Add(28, "Which patch", Add(37, "Numbers of the joint"), 0, 3);
        near = Add(ProceduralResourceSchema.DivideKind, "Goes dark", Add(18, "With what is left", near, DomeFade(Add, steps, late, out gone)), late);
        var result = Add(18, "Colored", near, Add(1, "Color of the joints", 0, 0, .55f, 1.05f, 1.0f, 1));
        return ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Operations = [.. steps], OutputRegister = result, Blend = "additive", DoubleSided = true,
            OutputChannels = [new() { Register = result, Channel = 0 }, new() { Register = result, Channel = 1 }, new() { Register = result, Channel = 2 }, new() { Constant = 1 }]
        };
    }

    // The Render Graphs of the lines and the joints. Move is the same in both.
    private sealed class DomeDrawing
    {
        private readonly Builder _g = new();
        private readonly GraphSnapshot _default;
        private readonly Guid _particle, _output;

        private DomeDrawing(GraphSnapshot graph)
        {
            _default = graph;
            _particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind).Id;
            _output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind).Id;
        }

        private Pin Make(string kind, string name, params (string Input, object Value)[] inputs)
        {
            static (string, string, object) Typed(string id, object value) =>
                (id, value switch { double[] { Length: 3 } => "vector3", double[] => "vector4", int => "int", _ => "float" }, value);
            var node = _g.Add(kind, name, [.. inputs.Where(input => input.Value is not Pin).Select(input => Typed(input.Input, input.Value))]);
            foreach (var (input, value) in inputs)
            {
                if (value is not Pin from) continue;
                // Render Particle stands outside the blocks: every block reads it.
                if (from.Node == _particle) _outs.Add(new(from.Node, node, input, from.Port));
                else _g.Wire(from.Node, node, input, from.Port);
            }
            return new(node, GraphNodeDefinition.Find(_g.Node(node).Kind)!.OutputPorts?.Any(port => port.Id == "value") == true ? "value" : null);
        }
        private Pin Of(string attribute) => new(_particle, attribute);
        private Pin Mad(string name, object a, object b, object c) => Make("Mad", name, ("a", a), ("b", b), ("c", c));
        private Pin Times(string name, object a, object b) => Make("Multiply", name, ("a", a), ("b", b));
        private Pin Soft(string name, object a, object low, object high) => Make("Smoothstep", name, ("a", a), ("b", low), ("c", high));
        private Pin Three(string name, object a) => Make("ScalarToVector3", name, ("a", a));

        // A soft pattern of a place and the time, -1 to 1: a wave whose crests another wave bends. The joints are drawn by a sprite, whose
        // Render Graph runs on the GPU and has no Noise there (#476), and both renderers must have the same pattern.
        private Pin Wave(string name, Pin place, Pin time, double[] by, double speed, double[] bend, double bendSpeed, double start)
        {
            Pin Phase(string what, double[] along, double fast, object from) => Make("Add", name + what, ("a", Make("DotVector3", name + what + ": place", ("a", place), ("b", along))), ("b", Mad(name + what + ": time", time, fast, from)));
            return Make("Sin", name, ("a", Phase(": wave", by, speed, Times(name + ": how bent", Make("Sin", name + ": bends", ("a", Phase(": bend", bend, bendSpeed, start))), 1.5))));
        }

        private readonly record struct Moved(Pin World, Pin Light, Pin Late);

        // Where a point is now and how bright, from its place of rest and the time.
        private Moved Move()
        {
            _g.Block("Opens", "Every point flies out from the middle to its place of rest. A soft wave over the dome lets some parts lead.\n点は中心から、休む場所まで飛び出します。ドームの上のゆるい波で、先に行く所と遅れる所ができます。");
            var age = Make("Time", "Time");
            var rest = Of("localPosition");
            var early = Wave("Leads or follows", rest, age, [.21, .34, -.26], 0, [-.31, .17, .39], 0, 1.1);
            var way = Make("Saturate", "Way, 0 to 1", ("a", Mad("Its own time", age, 1 / 1.9, Mad("Own start", early, .07, -.07))));
            var left = Make("Subtract", "Way that is left", ("a", 1d), ("b", way));
            var twice = Times("Squared", left, left);
            var open = Make("Subtract", "Fast, then slower and slower", ("a", 1d), ("b", Times("To the fourth", twice, twice)));

            _g.Block("Sways", "The slow sway: bent waves of the place of rest and of the time, nothing else. Lines and joints have the same nodes, so they stay together.\nゆっくりしたうねり。休む場所と時間だけで決まる、曲がった波です。線と結び目に同じノードがあるので、離れません。");
            var waves3 = Make("ComposeVector3", "Three waves",
                ("x", Wave("Across", rest, age, [.31, .74, -.42], .95, [-.38, .21, .47], .6, 0)),
                ("y", Wave("Up", rest, age, [-.66, .28, .55], .8, [.33, .49, -.25], -.7, 2.1)),
                ("z", Wave("Along", rest, age, [.58, -.47, .39], -.88, [.27, -.36, .44], .65, 4.2)));
            var sway = Make("MultiplyVector3", "Sway", ("a", waves3), ("b", Three("How far", Times("Only when open", open, .34))));
            var local = Make("AddVector3", "Place now", ("a", Make("MultiplyVector3", "On the dome", ("a", rest), ("b", Three("Size ×3", open)))), ("b", sway));
            var world = Make("TransformPoint", "In the world", ("point", local), ("matrix", new Pin(_g.Add("RenderContext", "Render Context"), "drawMatrix")));

            _g.Block("Light", "Bright while it opens, then calm, with soft waves of light.\n広がる間は明るく、その後は落ち着いて、光のやわらかな波が通ります。");
            var calm = Mad("Calm after the opening", Soft("Opened", age, .7, 2.6), -1.3, 2.3);
            var waves = Wave("Waves of light", rest, age, [.12, -.38, .16], 1.9, [.29, .11, -.33], .5, .7);
            var light = Times("Light", calm, Mad("With waves", waves, .5, 1d));
            // The materials divide by these numbers, so none of them is 0. The patch: .5 for the first that go dark, 1 for the last.
            return new(world, Make("Max", "Never 0", ("a", Times("Shown", Make("Max", "Never quite dark", ("a", light), ("b", .15)), Soft("After the start", way, .02, .2))), ("b", .0001)),
                Mad("Which patch goes later", early, .25, .75));
        }

        public static GraphSnapshot Lines(GraphSnapshot graph)
        {
            var make = new DomeDrawing(graph);
            var moved = make.Move();
            make._g.Block("Lines", "The color carries numbers for the material: a random value of the link, which comes from its direction, the light, the part of the width that is drawn, and how late the patch goes dark.\n色は、マテリアルに渡す数です。線の向きから作った乱数、明るさ、描く幅の割合、そのまとまりが暗くなる順番が入っています。");
            Pin Random(string name, double[] by) => make.Mad(name, make.Make("Sin", name + ": wave", ("a", make.Make("DotVector3", name + ": from the direction", ("a", make.Of("tangent")), ("b", by)))), .4, .6);
            var eye = new Pin(make._g.Add("MatrixAxes", "Camera"), "translation");
            make._g.Wire(make._g.Add("RenderView", "Render View"), eye.Node, "matrix", "matrix");
            var away = make.Make("LengthVector3", "Metres to the camera", ("a", make.Make("SubtractVector3", "From the camera", ("a", moved.World), ("b", eye))));
            var light = make.Make("Max", "Not right before the camera", ("a", make.Times("Fades near it", moved.Light, make.Soft("Far enough", away, .8, 2.6))), ("b", .0001));
            // Never so thin that it flickers, never a beam when it is near. Metres for each metre to the camera.
            var width = make.Make("Clamp", "Not too thin, not too thick", ("a", DomeLineWidth), ("b", make.Times("Thinnest", away, .0042)), ("c", make.Times("Thickest", away, .011)));
            // A link without lights is drawn on a narrower strip; the material shows the same line on it, with fewer pixels.
            var part = make.Mad("Part of the width", make.Make("Step", "Has lights", ("a", Random("Random 2", [311.3, 157.9, 413.1])), ("b", .74)), 1 - DomeNarrow, DomeNarrow);
            var numbers = make.Make("ComposeVector4", "Numbers for the material", ("r", Random("Random 1", [173.1, 291.7, 237.3])), ("g", light), ("b", part), ("a", moved.Late));
            make.Out("color", make.Make("Vector4ToColor", "As a color", ("a", numbers)));
            make.Out("size", make.Make("ScalarToVector2", "Width", ("a", make.Times("Width of the strip", width, part))));
            make.Out("position", moved.World);
            return make.Graph();
        }

        public static GraphSnapshot Joints(GraphSnapshot graph)
        {
            var make = new DomeDrawing(graph);
            var moved = make.Move();
            make._g.Block("Joints", "A little of its own light for every joint.\n結び目ごとに少し違う明るさです。");
            var own = make.Mad("Own light", make.Of("seed"), 1.1, .5);
            var light = make.Times("Light of the joint", moved.Light, own);
            make.Out("color", make.Make("Vector4ToColor", "As a color", ("a", make.Make("ComposeVector4", "Light", ("r", light), ("g", light), ("b", light), ("a", moved.Late)))));
            make.Out("position", moved.World);
            return make.Graph();
        }

        private readonly List<GraphConnectionSnapshot> _outs = [];
        private void Out(string slot, Pin value) => _outs.Add(new(value.Node, _output, slot, value.Port));
        private GraphSnapshot Graph()
        {
            var made = _g.Graph;
            var set = _outs.Where(edge => edge.TargetNodeId == _output).Select(edge => edge.TargetPortId).ToHashSet();
            // Two frames more: what every block reads, and where it all ends.
            var frame = made.Nodes.First(node => node.Kind == GraphNodeKind.Comment);
            GraphNodeSnapshot Frame(string title, string text) => frame with { Id = Guid.NewGuid(), Name = title, Parameters = [.. frame.Parameters!.Where(value => value.Id != "text"), new("text", "string", JsonSerializer.SerializeToElement(text))] };
            var given = Frame("Given", "What the renderer knows of each point. Every block reads it.\n点ごとにレンダラーが持つ値です。どのブロックもここから読みます。");
            var drawn = Frame("Drawn", "What is drawn.\n描かれるものです。");
            var frames = SnapshotLayout.Frames(made.Nodes, made.Connections).ToDictionary();
            foreach (var node in _default.Nodes) frames[node.Id] = node.Id == _particle ? given.Id : drawn.Id;
            GraphConnectionSnapshot[] wires = [.. _default.Connections.Where(edge => edge.TargetNodeId != _output || !set.Contains(edge.TargetPortId)), .. made.Connections, .. _outs];
            return made with { Nodes = SnapshotLayout.Arrange([given, drawn, .. made.Nodes, .. _default.Nodes], wires, frames), Connections = wires };
        }
    }
}
