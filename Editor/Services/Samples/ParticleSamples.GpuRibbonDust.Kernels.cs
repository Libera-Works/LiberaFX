using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// The Spawn and Update of the dust of GpuRibbonDust and GpuRibbonSleeve: a Graph Group for each thought. Noise, Fields and Point Sets
// have no node that a group in a kernel can hold; their cards stand between the groups.
public static partial class ParticleSamples
{
    /// <summary>A Graph Group in a kernel. A value is a Pin; a number in a call stands on the node.</summary>
    /// <param name="exact">Sine, Exp and Pow of the graphics card itself; false: as the project says, like a node that is placed by hand.</param>
    private sealed class KernelPart(string title, bool exact = true)
    {
        private readonly Builder _graph = new();

        public Pin In(string name, bool vector = false) => new(vector
            ? _graph.Add("GroupInputVector3", name, ("value", "vector3", new double[3])) : _graph.Add("GroupInputFloat", name, ("value", "float", 0d)), null);

        /// <summary>An input of another type, such as "Vector4".</summary>
        public Pin In(string name, string type) => new(_graph.Add("GroupInput" + type, name), null);

        /// <summary>From here on, new nodes stand in this comment frame: for a group with many nodes.</summary>
        public void Block(string title, string text) => _graph.Block(title, text);

        public void Out(string name, Pin value, string type = "Float") => _graph.Wire(value.Node, _graph.Add("GroupOutput" + type, name), null, value.Port);

        public Pin Make(string kind, string name, params (string Input, object Value)[] inputs)
        {
            (string, string, object)[] numbers = [.. inputs.Where(input => input.Value is not Pin).Select(input => (input.Input, input.Value is double[] ? "vector3" : "float", input.Value))];
            var node = _graph.Add(kind, name, numbers);
            // The GPU's own function, whatever the project setting for fast maths says.
            if (exact && kind is ("Sin" or "Exp" or "Pow")) _graph.SetParameter(node, "precision", "string", "exact");
            // A number and a vector fit together, as in the editor.
            if (kind is "Add" or "Subtract" or "Multiply" or "Lerp") _graph.Change(node, made => made with { IsPolymorphic = true });
            foreach (var (input, value) in inputs) if (value is Pin from) _graph.Wire(from.Node, node, input, from.Port);
            return new(node, GraphNodeDefinition.Find(_graph.Node(node).Kind)!.OutputPorts?.FirstOrDefault()?.Id);
        }
        public Pin Vector(string name, double x, double y, double z) => new(_graph.Add("FloatX3", name, ("value", "vector3", new[] { x, y, z })), null);
        public Pin Add(string name, object a, object b) => Make("Add", name, ("a", a), ("b", b));
        public Pin Less(string name, object a, object b) => Make("Subtract", name, ("a", a), ("b", b));
        public Pin Times(string name, object a, object b) => Make("Multiply", name, ("a", a), ("b", b));
        /// <summary>A number from 0 to 1 that each grain keeps.</summary>
        public Pin Random(string name, double index) => Make("RandomFloat", name, ("min", 0d), ("max", 1d), ("sampleIndex", index));
        /// <summary>What is left after a step of <paramref name="rate"/> a second.</summary>
        public Pin Left(string name, Pin step, double rate) => Make("Exp", name, ("a", Times(name + ": rate", step, -rate)));
        /// <summary>A random number between two, which each particle keeps.</summary>
        public Pin Between(string name, double index, (double Min, double Max) range) => Make("Lerp", name, ("a", range.Min), ("b", range.Max), ("c", Random(name + ": random", index)));
        /// <summary>An attribute that every particle has, by its pin on Particle Stage Input.</summary>
        public Pin Particle(string pin) => new(Make("CpuParticleAttributesInput", "Particle").Node, pin);
        public Pin Emitter() => new(Make("CpuParticleEmitterInput", "Emitter").Node, "matrix");
        /// <summary>A curve with straight lines between its keys.</summary>
        public Pin Curve(string name, Pin at, params (double At, double Value)[] keys)
        {
            var curve = _graph.AddCurve(name, new FCurveSnapshot([.. keys.Select(key => new FCurveKey(Guid.NewGuid(), key.At, key.Value, 0, 0, CurveInterpolation.Linear))]));
            _graph.Wire(at.Node, curve, "time", at.Port);
            return new(curve, null);
        }
        public Pin Step() => Make("DeltaTime", "Seconds of this step");

        public GraphNodeSnapshot Group
        {
            get { var stage = new Builder(); return stage.Node(stage.AddChild("GraphGroup", title, _graph.Graph)); }
        }
    }

    // Cold dust is blue, hot dust gold or pink; hot dust is also larger.
    private static GraphNodeSnapshot DustLook(bool squared)
    {
        var part = new KernelPart("Colour and size");
        part.Block("Blink", "Every grain gets brighter and darker at its own pace, by a fifth around 0.8.\n粒ごとに違う速さで明るくなったり暗くなったりします。0.8 を中心に、上下 0.2 です。");
        var pace = part.Add("Own pace", 1d, part.Times("Up to 3 more", 3d, part.Random("Slow or fast", 20)));
        var turn = part.Add("Where it is in its blink", part.Times("Time at its pace", part.Make("Time", "Time"), pace), part.Times("Own start", 6.2832, part.Random("Early or late", 21)));
        var blink = part.Add("Blink", .8, part.Times("A fifth", .2, part.Make("Sin", "Up and down", ("a", turn))));
        part.Block("Colour", "Between cold blue and hot gold or pink by the Heat, then darker or brighter with the blink. Change the colours here.\nHeat に応じて、冷たい青から、熱い金色かピンクになります。そこに明滅を掛けます。色はここで変えます。");
        var (heat, brightness) = (part.In("Heat"), part.In("Brightness"));
        var cold = part.Times("Cold colour", part.Make("LerpVector3", "Blue or light blue", ("a", new[] { .13, .45, 1.35 }), ("b", new[] { .5, .9, 1.45 }), ("c", part.Random("Which blue", 22))), brightness);
        var hot = part.Make("LerpVector3", "Gold or pink", ("a", new[] { 3.4, .95, .12 }), ("b", new[] { 3, .5, .75 }), ("c", part.Random("Which hot colour", 23)));
        var still = part.Times("Cold part", cold, part.Less("Less blue when hot", 1d, part.Times("Heat takes 60 %", .6, heat)));
        var glow = part.Times("Hot part", hot, heat);
        if (squared) glow = part.Times("Only when very hot", glow, heat);
        var shine = part.Times("Colour now", part.Add("Cold and hot", still, glow), blink);
        var lanes = part.Make("BreakVector3", "Red, green, blue", ("a", shine)).Node;
        part.Out("Color", part.Make("ComposeVector4", "Opaque", ("r", new Pin(lanes, "x")), ("g", new Pin(lanes, "y")), ("b", new Pin(lanes, "z")), ("a", 1d)), "Vector4");
        part.Block("Size", "A hot grain is about twice as wide.\n熱い粒は、約 2 倍の幅になります。");
        var side = part.Times("Side", part.In("Width"), part.Add("Larger when hot", 1d, part.Times("Heat adds", 1.1, heat)));
        part.Out("Size", part.Make("ScalarToVector2", "Both sides", ("a", side)), "Vector2");
        return part.Group;
    }

    // Half of the dust fills a box, half lies along the path, so the ribbons always have something to light.
    private static GraphNodeSnapshot DustPlace()
    {
        var part = new KernelPart("Place in the cloud");
        var path = part.In("On the path", vector: true);
        var cube = part.Make("ComposeVector3", "In a cube", ("x", part.Random("Left to right", 1)), ("y", part.Random("Low to high", 2)), ("z", part.Random("Back to front", 3)));
        var box = part.Make("MultiplyVector3", "In the box", ("a", part.Make("SubtractVector3", "Around its middle", ("a", cube), ("b", new[] { .5, .5, .62 }))), ("b", new[] { 40d, 22, 24 }));
        Pin Two(string name, double index) => part.Add(name + ", mostly in the middle", part.Random(name + ", first", index), part.Random(name + ", second", index + 1));
        var spread = part.Make("SubtractVector3", "Around 0", ("a", part.Make("ComposeVector3", "Beside", ("x", Two("Sideways", 4)), ("y", Two("Up", 6)), ("z", Two("Forward", 8)))), ("b", new[] { 1d, 1, 1 }));
        var beside = part.Add("Near the path", path, part.Times("Up to 3.2 m away", spread, 3.2));
        part.Out("Place", part.Make("LogicRuntimeSelectVector3", "Half in the box, half near the path", ("number", part.Random("Which half", 11)), ("limit", .5), ("below", box), ("reached", beside)), "Vector3");
        return part.Group;
    }

    // A few grains (random to the power 40) are large and bright.
    private static GraphNodeSnapshot DustGrain()
    {
        var part = new KernelPart("Width and brightness");
        var (large, bright) = (part.Random("Small or large", 12), part.Random("Dim or bright", 13));
        var rare = part.Make("Pow", "Only a few", ("a", large), ("b", 40d));
        part.Out("Width", part.Add("Width in metres", part.Add("Most of them", .036, part.Times("A little larger", .034, large)), part.Times("The few large ones", .07, rare)));
        part.Out("Brightness", part.Add("How bright", part.Add("Most are dim", .18, part.Times("Fewer are bright", part.Times("Up to 0.55", .55, bright), bright)), part.Times("The few bright ones", 1.2, rare)));
        return part.Group;
    }

    /// <summary>Near a ribbon a grain gets hot at once; then it cools.</summary>
    private static GraphNodeSnapshot DustHeat(double cooling)
    {
        var part = new KernelPart("Heat up and cool down");
        var (near, heat) = (part.In("Influence"), part.In("Heat"));
        part.Out("Heat", part.Make("Max", "The hotter of the two", ("a", part.Times("Cooler", heat, part.Left("What stays", part.Step(), cooling))),
            ("b", part.Make("Smoothstep", "Heat from the ribbon", ("a", near), ("b", 0d), ("c", 1d)))));
        return part.Group;
    }

    /// <summary>The speed after a push, with some air that brakes.</summary>
    private static GraphNodeSnapshot DustSpeed(string title, Func<KernelPart, Pin> push)
    {
        var part = new KernelPart(title);
        var step = part.Step();
        var faster = part.Add("Speed with the push", part.In("Velocity", vector: true), part.Times("Push in this step", push(part), step));
        part.Out("Velocity", part.Times("Braked by the air", faster, part.Left("Speed that stays", step, 1.3)), "Vector3");
        return part.Group;
    }

    // Along with the ribbons, and in towards them.
    private static GraphNodeSnapshot DustStirred() => DustSpeed("Fly along and draw in", part =>
    {
        var (carry, near, direction) = (part.In("Carry", vector: true), part.In("Influence"), part.In("Direction", vector: true));
        return part.Less("Along and in", part.Times("55 %", part.Times("Along with the ribbons", carry, near), .55), part.Times("Close to the line", part.Times("Towards it", direction, 2.2), part.Times("Influence, late", near, near)));
    });

    // Each grain holds on with its own strength, so the sleeve frays behind the front.
    private static GraphNodeSnapshot DustGripped() => DustSpeed("Hold on to the ribbon", part =>
        part.Times("Along with the ribbon", part.In("Carry", vector: true), part.Add("Grip", .4, part.Times("Weak or strong", 1.2, part.Random("Own grip", 30)))));

    private static (KernelGraph[] Kernels, GraphNodeSnapshot[] Groups) DustKernels(RibbonDustLook look, DslLoweringOptions options)
    {
        static GpuNode Number(string id, GpuType type, params double[] value) => new() { Id = id, Op = GpuOp.Constant, Type = type, Value = [.. value] };
        static string Math(KernelCards kernel, string id, GpuOp op, GpuType type, params string[] inputs) => kernel.Node(new() { Id = id, Op = op, Type = type, Inputs = [.. inputs] });
        void Looks(KernelCards kernel, string heat, string width, string brightness)
        {
            var shown = kernel.Group("look", DustLook(look.Squared), ("Heat", heat), ("Width", width), ("Brightness", brightness));
            kernel.Write("Color", shown("Color"));
            kernel.Write("Size", shown("Size"));
        }

        var spawn = new KernelCards(GpuDsl.Compile("""
            @Position = pointSetRead("Position", pointSetSample("Path:curve", random(@Seed, 10u)));
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Heat = 0;
            """, "spawn", KernelStage.Spawn, options: options), "Dust");
        var place = spawn.Group("place", DustPlace(), ("On the path", spawn.Written("Position")))("Place");
        // Noise moves it into thick and thin places.
        var at = Math(spawn, "noisePlace", GpuOp.Mul, GpuType.Float3, place, spawn.Node(Number("noiseScale", GpuType.Float, .35)));
        var (octaves, gain) = (spawn.Node(Number("octaves", GpuType.Int, 3)), spawn.Node(Number("gain", GpuType.Float, .5)));
        var noise = new[] { 3, 4, 5 }.Select(seed => Math(spawn, $"noise{seed}", GpuOp.Fbm, GpuType.Float, at, spawn.Node(Number($"noiseSeed{seed}", GpuType.UInt, seed)), octaves, gain)).ToArray();
        var moved = Math(spawn, "noiseMetres", GpuOp.Mul, GpuType.Float3, Math(spawn, "noiseVector", GpuOp.Compose, GpuType.Float3, noise), spawn.Node(Number("noiseReach", GpuType.Float, 6)));
        spawn.Write("Position", Math(spawn, "moved", GpuOp.Add, GpuType.Float3, place, moved));
        var grain = spawn.Group("grain", DustGrain());
        foreach (var attribute in new[] { "Width", "Brightness" }) spawn.Write(attribute, grain(attribute));
        Looks(spawn, spawn.Written("Heat"), grain("Width"), grain("Brightness"));

        // The drift is a slow curl of the air.
        var update = new KernelCards(GpuDsl.Compile("""
            @Position = curlnoise(@Position * 0.25 + float3(0, time * 0.05, 0), 7u, 2i, 0.5) * 0.2;
            """, "update", KernelStage.Update, options: options), "Dust");
        var (position, delta, drift) = (update.Attribute("Position", GpuType.Float3), update.Delta(), update.Written("Position"));
        string Field(string name, GpuType type)
        {
            if (!GpuWorldFields.TryParse(name, out var field, out var selector)) throw new InvalidOperationException(name);
            return update.Node(new() { Id = "field" + name.Replace(":", "", StringComparison.Ordinal), Op = GpuOp.WorldField, Type = type, Inputs = [position], Resource = field, ComponentIndex = selector });
        }
        var influence = Field(look.Near + ":influence", GpuType.Float);
        var heat = update.Group("heat", DustHeat(look.Cooling), ("Influence", influence), ("Heat", update.Attribute("Heat", GpuType.Float)))("Heat");
        update.Write("Heat", heat);
        var (before, carry) = (update.Attribute("Velocity", GpuType.Float3), Field(RibbonDustCarry + ":velocity", GpuType.Float3));
        var velocity = look.Gripped
            ? update.Group("speed", DustGripped(), ("Velocity", before), ("Carry", carry))("Velocity")
            : update.Group("speed", DustStirred(), ("Velocity", before), ("Carry", carry), ("Influence", influence), ("Direction", Field(look.Near + ":direction", GpuType.Float3)))("Velocity");
        update.Write("Velocity", velocity);
        update.Write("Position", Math(update, "moved", GpuOp.Add, GpuType.Float3, position,
            Math(update, "way", GpuOp.Mul, GpuType.Float3, Math(update, "speedAndDrift", GpuOp.Add, GpuType.Float3, velocity, drift), delta)));
        Looks(update, heat, update.Attribute("Width", GpuType.Float), update.Attribute("Brightness", GpuType.Float));
        return ([spawn.Kernel, update.Kernel], [.. spawn.Groups, .. update.Groups]);
    }
}
