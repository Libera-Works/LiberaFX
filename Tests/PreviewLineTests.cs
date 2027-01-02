using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Native;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Tests;

/// <summary>#510 (docs/design/preview-lines.md): the lines that the live preview draws over an effect.</summary>
internal static unsafe class PreviewLineTests
{
    private const PreviewLines Both = PreviewLines.Speed | PreviewLines.Shapes;

    /// <param name="packages">A folder for the packages of Tests/Engines/preview_lines.py; then nothing else is done.</param>
    public static void Run(string? packages = null)
    {
        if (packages is not null)
        {
            Directory.CreateDirectory(packages);
            foreach (var (name, graph) in new[] { ("cpu", Standing()), ("gpu", OnGpu(Standing())) })
            {
                File.WriteAllBytes(Path.Combine(packages, name + ".lfxp"), Bytes(Compile(graph, Both)));
                File.WriteAllBytes(Path.Combine(packages, name + "-off.lfxp"), Bytes(Compile(graph, PreviewLines.None)));
            }
            var rope = BundledSamples.Open("CpuConstraintRope");
            foreach (var (name, graph, hanging) in new[] { ("cpu", Standing(pulled: true), rope), ("gpu", OnGpu(Standing(pulled: true)), OnGpu(rope)) })
            {
                File.WriteAllBytes(Path.Combine(packages, name + "-forces.lfxp"), Bytes(Compile(graph, PreviewLines.Forces)));
                foreach (var (part, lines) in new[] { ("rope", PreviewLines.None), ("links", PreviewLines.Links), ("order", PreviewLines.Order) })
                    File.WriteAllBytes(Path.Combine(packages, name + "-" + part + ".lfxp"), Bytes(Compile(hanging, lines)));
            }
            return;
        }
        Cards();
        Values();
        Switches();
        Sends();
        Console.WriteLine("Preview lines PASS: speed and forces on the CPU and the GPU, planes, balls and boxes, links and the order of points, off without a byte, and the particles play as before.");
    }

    /// <summary>What the compiler makes of them; needs no native library.</summary>
    internal static void Cards()
    {
        foreach (var (name, graph) in new[] { ("CPU", CollideFixtures.Sparks()), ("GPU", OnGpu(CollideFixtures.Sparks())) })
        {
            var (off, speed, shapes) = (Compile(graph, PreviewLines.None), Compile(graph, PreviewLines.Speed), Compile(graph, PreviewLines.Shapes));
            Require(Bytes(off).SequenceEqual(Bytes(SpawnableGroupPackage.Compile(graph))), name + ": switched off, the package has the same bytes as one that knows no lines.");
            Require(Bytes(speed).SequenceEqual(Bytes(Compile(graph, PreviewLines.Speed))) && Bytes(shapes).SequenceEqual(Bytes(Compile(graph, PreviewLines.Shapes))), name + ": two compiles give the same lines.");
            foreach (var lines in new[] { speed, shapes })
                Require(Plays(lines) == Plays(off), name + ": the particles play as without lines.");
            Require(Sprites(speed) == Sprites(off) + 1 && Ribbons(speed).Count == 0, $"{name}: one more draw shows the speed: {Sprites(off)} -> {Sprites(speed)}.");
            Require(Sprites(shapes) == Sprites(off) && Ribbons(shapes).Count == 2, $"{name}: the crate and the ground have an outline each: {Ribbons(shapes).Count}.");
            var card = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
            Require(Bytes(Compile(graph, Both, [card.Id])).SequenceEqual(Bytes(Compile(graph, PreviewLines.None, [card.Id]))), name + ": a system that is hidden has no lines.");
        }
        Outlines();
        Topologies();
        Forces();
    }

    /// <summary>Links and the order of points are ribbons along the topologies that are there.</summary>
    private static void Topologies()
    {
        foreach (var (name, graph) in new[] { ("the rope", BundledSamples.Open("CpuConstraintRope")), ("the rope on the GPU", OnGpu(BundledSamples.Open("CpuConstraintRope"))), ("the cloth", BundledSamples.Open("CpuConstraintCloth")) })
        {
            var (off, links, order, all) = (Compile(graph, PreviewLines.None), Compile(graph, PreviewLines.Links), Compile(graph, PreviewLines.Order), Compile(graph, PreviewLines.Links | PreviewLines.Order));
            Require(new[] { links, order, all }.All(lines => Plays(lines) == Plays(off)), name + ": the particles play as without lines.");
            Require(Bytes(Compile(graph, PreviewLines.Links | PreviewLines.Order)).SequenceEqual(Bytes(all)), name + ": two compiles give the same lines.");
            Require(Drawn(links) > Drawn(off) && Drawn(order) > Drawn(off) && Drawn(all) == Drawn(links) + Drawn(order) - Drawn(off),
                $"{name}: ribbons: {Drawn(off)}, with links {Drawn(links)}, with the order {Drawn(order)}, with both {Drawn(all)}.");
            var card = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
            var wanted = ParticleConnect.Constraints(card).SelectMany(ParticleConnect.Links).ToArray();
            var added = PreviewLineCards.Add(graph, PreviewLines.Links, null).Nodes.Single(node => node.Id == card.Id).ChildGraph!.Nodes.Skip(card.ChildGraph!.Nodes.Count);
            Require(wanted.Length > 0 && added.Select(node => TopologyLayer.Text(node, TopologyLayer.DrawParameter)).SequenceEqual(wanted), name + ": one ribbon along each topology that the solver links with.");
            Require(PreviewLineCards.Undrawn(graph, PreviewLines.Links | PreviewLines.Order).Topologies.Count == 0, name + ": all of them are drawn.");
        }
        // The cloth builds 8 topologies already, so there is no room on the GPU: it plays, and the panel names what has no line.
        var full = OnGpu(BundledSamples.Open("CpuConstraintCloth"));
        var without = PreviewLineCards.Undrawn(full, PreviewLines.Links | PreviewLines.Order).Topologies;
        var (bare, asked) = (Compile(full, PreviewLines.None), Compile(full, PreviewLines.Links | PreviewLines.Order));
        Require(Plays(asked) == Plays(bare) && without.Count > 0, $"Lines never stop a GPU particle that has no room for them: {Drawn(bare)} ribbons, {Drawn(asked)} with lines, none for {string.Join(", ", without)}.");
        foreach (var (name, count) in new[] { ("CpuPointSetTopology", 2), ("CpuCollideSparks", 0), ("GpuRibbonDust", 1) })
        {
            var graph = BundledSamples.Open(name);
            var (off, order) = (Compile(graph, PreviewLines.None), Compile(graph, PreviewLines.Order));
            Require(Drawn(order) == Drawn(off) + count && Plays(order) == Plays(off), $"{name}: {count} topologies have a line of their order, not {Drawn(order) - Drawn(off)}.");
            Require(count > 0 || Bytes(order).SequenceEqual(Bytes(off)), name + ": nothing to draw changes nothing.");
            Require(Bytes(Compile(graph, PreviewLines.Links)).SequenceEqual(Bytes(off)), name + ": without a Constraint there are no links.");
        }
        // A GPU particle also builds topologies that only its solver or a Point Set reads.
        static int Drawn(SpawnableGroupPackage package) => Ribbons(package).Count +
            Gpu(package).Sum(program => (program!["delivery"]!["topologyDraws"] as JsonArray)?.Count(draw => draw!["publishOnly"]?.GetValue<bool>() != true) ?? 0);
    }

    /// <summary>A line of force needs room in the particle; without it the effect plays as before, and the card is named.</summary>
    private static void Forces()
    {
        foreach (var (name, sample) in new[] { ("sparks", CollideFixtures.Sparks()), ("the cloth", BundledSamples.Open("CpuConstraintCloth")) })
            foreach (var graph in new[] { sample, OnGpu(sample) })
            {
                Require(Sprites(Compile(graph, PreviewLines.Forces)) == Sprites(Compile(graph, PreviewLines.None)) + 1 && PreviewLineCards.Undrawn(graph, PreviewLines.Forces).Forces.Count == 0, name + ": one draw more shows the forces.");
                Require(Bytes(Compile(graph, PreviewLines.Forces)).SequenceEqual(Bytes(Compile(graph, PreviewLines.Forces))), name + ": two compiles give the same lines of force.");
            }
        // 24 vectors, all of them written, are the most of a GPU particle without Constraints; one more has no line.
        var sparks = OnGpu(CollideFixtures.Sparks());
        Require(Sprites(Compile(Full(sparks, 24), PreviewLines.Forces)) == Sprites(Compile(Full(sparks, 24), PreviewLines.None)) + 1, "A full GPU particle still has room for the line.");
        var over = Full(sparks, 25);
        Require(Bytes(Compile(over, PreviewLines.Forces)).SequenceEqual(Bytes(Compile(over, PreviewLines.None))) && PreviewLineCards.Undrawn(over, PreviewLines.Forces).Forces.Count == 1,
            "A GPU particle without room has no line of force, plays as before and is named.");

        static GraphSnapshot Full(GraphSnapshot graph, int vectors)
        {
            var attributes = Enumerable.Range(0, vectors).Select(index => new ParticleAttribute("own" + index, "FloatX3")).ToArray();
            graph = Changed(graph, (_, node) => node, stage =>
            {
                var start = stage.Nodes.Single(node => Name(node) == "CpuParticleStageEvent");
                var self = Of("CpuParticleAttributesInput", start) with { Id = Guid.NewGuid() };
                var sets = attributes.Select(attribute => Of("CpuParticleSetAttribute", start, ("attribute", "string", attribute.Name), ("type", "string", attribute.Type)) with { Id = Guid.NewGuid() }).ToArray();
                var chain = sets.Select((set, index) => new GraphConnectionSnapshot(index == 0 ? start.Id : sets[index - 1].Id, set.Id, "signal", "then"));
                return new([.. stage.Nodes, self, .. sets], [.. stage.Connections.Select(edge => edge.SourceNodeId == start.Id ? edge with { SourceNodeId = sets[^1].Id, SourcePortId = "then" } : edge),
                    .. chain, .. sets.Select(set => new GraphConnectionSnapshot(self.Id, set.Id, "value", "velocity"))]);
            });
            return graph with { Nodes = [.. graph.Nodes.Select(node => CpuParticleSchema.IsContainer(node.Kind) ? ParticleAttributeSchema.Synchronize(node with { Parameters = ParticleAttributeSchema.WithList(node.Parameters, attributes) }, attributes) : node)] };
        }
    }

    private static void Outlines()
    {
        var sparks = CollideFixtures.Sparks();
        var drawn = Ribbons(Compile(sparks, PreviewLines.Shapes)).Select(Points).ToArray();
        double[] centre = [1.2, .3, 0];
        var box = drawn.Single(points => points.Any(point => point[1] > .55));
        Require(box.Length == 30 && box.All(point => Near(Enumerable.Range(0, 3).Max(axis => Math.Abs(point[axis] - centre[axis])), .3)), "Every point of the crate's outline is on the crate.");
        Require(Enumerable.Range(0, 3).All(axis => Near(box.Max(point => point[axis]), centre[axis] + .3) && Near(box.Min(point => point[axis]), centre[axis] - .3)), "The outline reaches all six faces.");
        var ground = drawn.Single(points => points != box);
        Require(ground[..^2].All(point => Near(point[1], 0)) && ground[^1][1] > .4, "The ground lies at its Point, and its Normal stands on it.");

        // A ball, the normal of a slope, and a card that nothing reads.
        var ball = Changed(sparks, (_, node) => Name(node) == "CollideBox" ? Of("CollideSphere", node, ("center", "vector3", new[] { 1d, 2, 3 }), ("sphereRadius", "float", .5)) : node);
        var round = Ribbons(Compile(ball, PreviewLines.Shapes)).Select(Points).Single(points => points.Length > 50);
        Require(round.All(point => Near(Math.Sqrt(Square(point[0] - 1) + Square(point[1] - 2) + Square(point[2] - 3)), .5)), "Every point of the ball's outline is on the ball.");
        // A text of a card has at most 4,096 characters; long numbers must not make the points longer than that, which would stop the whole preview.
        double[] far = [-12.345678901234, 2.345678901234, -123.456789012345];
        var odd = Changed(sparks, (_, node) => Name(node) == "CollideBox" ? Of("CollideSphere", node, ("center", "vector3", far), ("sphereRadius", "float", 1 / 3d)) : node);
        var exact = Ribbons(Compile(odd, PreviewLines.Shapes)).Select(Points).Single(points => points.Length > 50);
        Require(exact.All(point => Near(Math.Sqrt(Square(point[0] - far[0]) + Square(point[1] - far[1]) + Square(point[2] - far[2])), 1 / 3d)), "A ball with long numbers has its outline too.");
        var endless = Changed(sparks, (_, node) => Name(node) == "CollideBox" ? Of("CollideSphere", node, ("center", "vector3", new[] { 1.2345678901234567e15, 1.2345678901234567e15, 1.2345678901234567e15 }), ("sphereRadius", "float", 1 / 3d)) : node);
        Require(Ribbons(Compile(endless, PreviewLines.Shapes)).Count == 1 && PreviewLineCards.Undrawn(endless, PreviewLines.Shapes).Shapes.Count == 1, "An outline that does not fit is left out and named.");
        var slope = Changed(sparks, (_, node) => Name(node) == "CollidePlane" ? Set(Set(node, "normal", "vector3", new[] { 3d, 4, 0 }), "point", "vector3", new[] { 0d, 1, 0 }) : node);
        var tilted = Ribbons(Compile(slope, PreviewLines.Shapes)).Select(Points).Single(points => points.Length == 12);
        Require(tilted[..^2].All(point => Near(point[0] * .6 + (point[1] - 1) * .8, 0)), "A slope's outline lies in the slope.");
        var loose = Changed(sparks, (stage, node) => node, stage => stage with { Nodes = [.. stage.Nodes, Of("CollideSphere", stage.Nodes[0]) with { Id = Guid.NewGuid() }] });
        Require(Ribbons(Compile(loose, PreviewLines.Shapes)).Count == 2, "A Collide card that nothing reads has no outline.");

        // The place over a pin of the card: a Transform takes the wire. Worked out in the stage: each particle has a shape of its own.
        var input = Of("CpuParticleInputVector3", sparks.Nodes[0]) with { Id = Guid.NewGuid() };
        var wired = Changed(sparks, (_, node) => node, stage => To(stage, input, "center"));
        var place = Of("FloatX3", sparks.Nodes[0], ("value", "vector3", new[] { 4d, 5, 6 })) with { Id = Guid.NewGuid() };
        var card = wired.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        wired = wired with { Nodes = [.. wired.Nodes, place], Connections = [.. wired.Connections, new(place.Id, card.Id, CpuParticleSchema.PortId(input.Id), null)] };
        var moved = Ribbons(Compile(wired, PreviewLines.Shapes));
        var around = moved.Select(Points).Single(points => points.Length == 30);
        Require(around.All(point => Near(point.Max(Math.Abs), .3)), "With its Center on a wire the outline is made around 0 and placed by a matrix.");
        Require(PreviewLineCards.Undrawn(wired, Both).Shapes.Count == 0 && PreviewLineCards.Undrawn(sparks, Both).Shapes.Count == 0, "All of them are drawn.");
        // The Draw Matrix of the card moves its particles, so it moves the outlines: through the Transform when there is one.
        var home = Of("Transform", sparks.Nodes[0]) with { Id = Guid.NewGuid() };
        foreach (var (graph, through) in new[] { (sparks, 0), (wired, 1) })
        {
            var owner = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
            var before = graph with { Nodes = [.. graph.Nodes, home], Connections = [.. graph.Connections, new(home.Id, owner.Id, "drawMatrix", "value")] };
            var placed = PreviewLineCards.Add(before, PreviewLines.Shapes, null).Connections.Where(edge => edge.SourceNodeId == home.Id && edge.TargetNodeId != owner.Id).ToArray();
            Require(placed.Length == 2 && placed.All(edge => edge.SourcePortId == "value") && placed.Count(edge => edge.TargetPortId == "parent") == through && placed.Count(edge => edge.TargetPortId == "drawMatrix") == 2 - through,
                "Both outlines lie where the Draw Matrix of the Particle card puts its particles.");
        }
        var worked = Of("AddVector3", sparks.Nodes[0]) with { Id = Guid.NewGuid() };
        var calculated = Changed(sparks, (_, node) => node, stage => To(stage, worked, "center"));
        Require(PreviewLineCards.Undrawn(calculated, Both).Shapes is ["Crate"] && Ribbons(Compile(calculated, PreviewLines.Shapes)).Count == 1, "A Center that the stage works out has no outline, and the card is named.");

        static GraphSnapshot To(GraphSnapshot stage, GraphNodeSnapshot source, string port) => stage.Nodes.FirstOrDefault(node => Name(node) == "CollideBox") is { } crate
            ? stage with { Nodes = [.. stage.Nodes, source], Connections = [.. stage.Connections, new(source.Id, crate.Id, port, null)] } : stage;
    }

    /// <summary>The Render Graphs of the lines, run by Core, over particles that it plays.</summary>
    private static void Values()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath()); // LiberaNative finds it by its name now
        try
        {
            SpeedValues();
            ForceLine();
            ForceValues(CollideFixtures.Sparks(), falls: true);
            ForceValues(BundledSamples.Open("CpuConstraintRope"), falls: false);
        }
        finally { NativeLibrary.Free(library); }
    }

    private static void SpeedValues()
    {
        var graph = CollideFixtures.Sparks();
        var capacity = CpuParticleCompilation.Parameter(graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)), "capacity").GetDouble();
        using var line = new DrawnLine(PreviewLineCards.Add(graph, PreviewLines.Speed, null), "Speed");
        (double[] Position, double[] Up, double[] Size) Draw(double[] velocity, double random) => line.Of(Particle([1, 2, 3], velocity, random), []);
        double[] way = [0, 30, 40]; // 50 m/s: 5 m in 0.1 s
        var drawn = Draw(way, 0);
        Require(Same(drawn.Position, [1, 3.5, 5]) && Same(drawn.Up, [0, .6, .8]) && Near(drawn.Size[1], PreviewLineCards.Seconds * 50), "The line starts at the particle, lies along its Velocity and is as long as its way in 0.1 s.");
        Require(Same(Draw([0, 0, 0], 0).Size, [0, 0]), "A particle at rest has no line.");
        var share = PreviewLineCards.Most / capacity;
        Require(share < 1 && Draw(way, share * .9).Size[1] > 1 && Same(Draw(way, share * 1.1).Size, [0, 0]), $"The Seed picks the same {PreviewLineCards.Most} of {capacity} particles in every frame.");
    }

    private static void ForceLine()
    {
        using var line = new DrawnLine(ParticleAttributeLowering.Lower(PreviewLineCards.Add(CollideFixtures.Sparks(), PreviewLines.Forces, null)), "Forces");
        const double step = 1 / 60.0;
        (double[] Position, double[] Up, double[] Size) After(double[] now, double[] before, double time) => line.Of(Particle([2, 1, 3], now, 0), [.. before, time]); // not above the camera, where a line that points at it turns as the camera
        var falls = After([3, -2, 0], [3, -2 + 9.81 * step, 0], step);
        Require(Math.Abs(falls.Size[1] - 9.81 * PreviewLineCards.PerAcceleration) < 1e-3 && Same(falls.Up, [0, -1, 0]) && falls.Position[1] < 1, $"Gravity pulls down, whatever way the particle flies: {falls.Size[1]} m along {string.Join(", ", falls.Up)} at {falls.Position[1]}.");
        Require(Math.Abs(After([0, 5, 0], [0, -5, 0], step).Size[1] - PreviewLineCards.Longest) < 1e-3, "The line of a bounce is cut.");
        Require(Same(After([0, 5, 0], [0, 5, 0], step).Size, [0, 0]) && Same(After([0, 5, 0], [0, 0, 0], 0).Size, [0, 0]), "Nothing pushes it, or it was born just now: no line.");
    }

    // The particles move to the last bit as without the line, and it shows what changed their Velocity.
    private static void ForceValues(GraphSnapshot graph, bool falls)
    {
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id;
        var (plain, lined) = (Played(Compile(graph, PreviewLines.None), system, 0), Played(Compile(graph, PreviewLines.Forces), system, 4));
        using var line = new DrawnLine(ParticleAttributeLowering.Lower(PreviewLineCards.Add(graph, PreviewLines.Forces, null)), "Forces");
        var (fell, pushed) = (0, 0);
        Require(plain.Count == lined.Count && plain[^1].Particles.Length > 1, "Both play.");
        foreach (var (one, other) in plain.Zip(lined))
        {
            Require(one.Particles.Length == other.Particles.Length, "With a line of force as many particles live.");
            for (var index = 0; index < one.Particles.Length; index++)
            {
                var (a, b) = (one.Particles[index], other.Particles[index]);
                Require(a.id == b.id && Three(a, false).SequenceEqual(Three(b, false)) && Three(a, true).SequenceEqual(Three(b, true)), "With a line of force a particle moves as without.");
                b.random = 0; // picked
                var drawn = line.Of(b, other.Custom.AsSpan(index * 4, 4).ToArray());
                Require(drawn.Size[1] <= PreviewLineCards.Longest + 1e-4, $"No line of force is longer than {PreviewLineCards.Longest} m: {drawn.Size[1]}.");
                if (Math.Abs(drawn.Size[1] - 9.81 * PreviewLineCards.PerAcceleration) < 1e-3 && Near(drawn.Up[1], -1)) fell++;
                else if (drawn.Size[1] > 1e-3) pushed++;
            }
        }
        Require(pushed > 0 && (!falls || fell > pushed), $"Gravity has a line of {9.81 * PreviewLineCards.PerAcceleration:F2} m down ({fell}), a wall and a link another ({pushed}).");
    }

    private static NativeRenderParticle Particle(double[] position, double[] velocity, double random)
    {
        var particle = new NativeRenderParticle { life = 1, random = random };
        for (var axis = 0; axis < 3; axis++) (particle.position[axis], particle.velocity[axis]) = (position[axis], velocity[axis]);
        return particle;
    }

    private static double[] Three(NativeRenderParticle particle, bool velocity) => velocity
        ? [particle.velocity[0], particle.velocity[1], particle.velocity[2]] : [particle.position[0], particle.position[1], particle.position[2]];

    private static List<(NativeRenderParticle[] Particles, double[] Custom)> Played(SpawnableGroupPackage package, Guid system, int custom)
    {
        var (bytes, root, id) = (Bytes(package), new byte[16], system.ToByteArray(bigEndian: true));
        var frames = new List<(NativeRenderParticle[], double[])>();
        ulong host;
        fixed (byte* data = bytes) Require(LiberaNative.libera_spawnable_host_create(data, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 1_000_000, out host) == 0, "The package plays.");
        try
        {
            for (var frame = 0; frame <= 90; frame++)
            {
                Require(LiberaNative.libera_spawnable_host_advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0) == 0, "The effect goes on.");
                var (particles, values) = (new NativeRenderParticle[256], new double[256 * Math.Max(custom, 1)]);
                uint written;
                fixed (byte* container = root, name = id)
                fixed (NativeRenderParticle* to = particles)
                fixed (double* own = values)
                    Require(LiberaNative.libera_spawnable_host_scoped_cpu_particle_read_render(host, container, 0, name, 0, to, 256, out written, custom == 0 ? null : own, (uint)custom) == 0, "The particles are read.");
                frames.Add((particles[..(int)written], values));
            }
        }
        finally { _ = LiberaNative.libera_spawnable_host_release(host); }
        return frames;
    }

    private sealed class DrawnLine : IDisposable
    {
        private readonly RenderGraphCompilation.Result _compiled;
        private readonly nint _graph;

        public DrawnLine(GraphSnapshot effect, string name)
        {
            _compiled = RenderGraphCompilation.Compile(effect.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).ChildGraph!.Nodes.Single(node => node.Name == name));
            fixed (byte* bytes = _compiled.Binary) Require(LiberaNative.libera_render_graph_create(bytes, (ulong)_compiled.Binary.Length, out _graph) == 0, "The Render Graph loads.");
        }

        public (double[] Position, double[] Up, double[] Size) Of(NativeRenderParticle particle, double[] custom)
        {
            var values = new double[_compiled.Stride];
            fixed (double* own = custom, to = values) Require(LiberaNative.libera_render_graph_evaluate(_graph, &particle, 1, own, (ulong)custom.Length, to) == 0, "The Render Graph runs.");
            double[] Output(string id, int width) => values.AsSpan(_compiled.Outputs.Single(item => item.Id == id).Offset, width).ToArray();
            return (Output("position", 3), Output("up", 3), Output("size", 2));
        }

        public void Dispose() => _ = LiberaNative.libera_render_graph_destroy(_graph);
    }

    private static void Switches()
    {
        var main = new MainViewModel();
        Require(main.PreviewLines == PreviewLines.None, "No line is drawn until somebody switches it on.");
        (main.ShowParticleSpeed, main.ShowCollisionShapes) = (true, true);
        Require(main.PreviewLines == Both, "Each switch has its own lines.");
        (main.ShowParticleSpeed, main.ShowCollisionShapes, main.ShowParticleForces, main.ShowConstraintLinks, main.ShowPointOrder) = (false, false, true, true, true);
        Require(main.PreviewLines == (PreviewLines.Forces | PreviewLines.Links | PreviewLines.Order), "A switch takes its lines away again, and none of the others.");
    }

    private static void Sends()
    {
        var graph = CollideFixtures.Sparks();
        var sender = new PackagePreviewSender();
        CompiledPreviewMessage Send(long sequence, PreviewLines lines, GraphSnapshot shown)
        {
            var message = sender.Prepare(new PreviewPublication(sequence, "lines", shown, new(true, 1, 60, 0, 120, true)) { Lines = lines }, false)!;
            sender.Sent(message);
            return message;
        }
        Require(Send(1, PreviewLines.None, graph).Kind == CompiledPreviewKind.Program && Send(2, PreviewLines.None, graph).Kind == CompiledPreviewKind.Playback, "The same effect goes on.");
        Require(Send(3, Both, graph).Kind == CompiledPreviewKind.Program, "A switch sends the effect again.");
        Require(Send(4, Both, graph).Kind == CompiledPreviewKind.Playback, "With lines the effect goes on too.");
        var lower = Changed(graph, (_, node) => Name(node) == "CollidePlane" ? Set(node, "point", "vector3", new[] { 0d, -1, 0 }) : node);
        Require(Send(5, Both, lower).Kind == CompiledPreviewKind.Program, "A shape that is moved takes its outline with it.");
        // A place on a wire is a number outside of the card: it goes to the engine alone, and the matrix of the outline reads the same one.
        var input = Of("CpuParticleInputVector3", graph.Nodes[0]) with { Id = Guid.NewGuid() };
        var wired = Changed(graph, (_, node) => node, stage => stage.Nodes.FirstOrDefault(node => Name(node) == "CollideBox") is { } crate
            ? stage with { Nodes = [.. stage.Nodes, input], Connections = [.. stage.Connections, new(input.Id, crate.Id, "center", null)] } : stage);
        var place = Of("FloatX3", graph.Nodes[0]) with { Id = Guid.NewGuid() };
        var card = wired.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        GraphSnapshot At(double x) => wired with
        {
            Nodes = [.. wired.Nodes, Set(place, "value", "vector3", new[] { x, 1, 0 })], Connections = [.. wired.Connections, new(place.Id, card.Id, CpuParticleSchema.PortId(input.Id), null)]
        };
        Require(Send(6, Both, At(1)).Kind == CompiledPreviewKind.Program && Send(7, Both, At(2)).Kind == CompiledPreviewKind.Scene, "A place on a wire moves particles and outline without a compile.");
    }

    /// <summary>A particle that stands at the origin with a Velocity of 20 m/s up, in a box of 3 m around (0, 1, 0). Its own sprite has no size.</summary>
    private static GraphSnapshot Standing(bool pulled = false)
    {
        var spawn = new GraphBuilder();
        var born = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(spawn.Add("CpuParticleStageEvent", "Spawn"), born, "signal", "then");
        spawn.Wire(spawn.Add("FloatX3", "Up", ("value", "vector3", new[] { 0d, 20, 0 })), born, "velocity");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", 1000d)), born, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { 0d, 0 })), born, "size");
        var update = new GraphBuilder();
        var (self, room, output) = (update.Add("CpuParticleAttributesInput", "Particle"), update.Add("CollideBox", "Room", ("center", "vector3", new[] { 0d, 1, 0 }),
            ("halfSize", "vector3", new[] { 1.5, 1.5, 1.5 }), ("inside", "float", 1d)), update.Add("CpuParticleAttributesOutput", "Update output"));
        update.Wire(update.Add("CpuParticleStageEvent", "Update"), output, "signal", "then");
        foreach (var port in new[] { "position", "velocity" }) update.Wire(self, room, port, port);
        update.Wire(room, output, "position", "value");
        if (pulled)
        {
            var pull = update.Add("CpuParticleIntegrateMotion", "Gravity", ("acceleration", "vector3", new double[] { 0, -9.81, 0 }));
            foreach (var (port, from) in new[] { ("position", "position"), ("velocity", "velocity"), ("delta", "stepDelta") }) update.Wire(self, pull, port, from);
            update.Wire(pull, output, "velocity", "velocity"); // its Position stays, so the line can be looked for
        }
        else update.Wire(room, output, "velocity", "velocity");
        var particle = new GraphBuilder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, 1).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        particle.Add("CpuParticleSpriteDraw", "Sprite");
        var root = new GraphBuilder();
        root.AddChild("CpuParticle", "Standing", particle.Graph, ("capacity", "int", 16));
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    private static SpawnableGroupPackage Compile(GraphSnapshot graph, PreviewLines lines, HashSet<Guid>? hidden = null) =>
        SpawnableGroupPackage.Compile(graph, options: new VfxCompileOptions { Lines = lines, HiddenPreviewNodeIds = hidden });
    private static byte[] Bytes(SpawnableGroupPackage package) => SpawnableGroupPackageBinary.Serialize(package);

    // The programs of the particles, without what draws them.
    private static string Plays(SpawnableGroupPackage package) => Convert.ToBase64String(package.CpuPrograms) + string.Join("\n", Gpu(package).Select(program => program!["delivery"]!["registerKernels"]!.ToJsonString())) +
        package.AutoDestroyWhenIdle + package.DynamicEmissionKeepAlive + package.RootGpuLifetime;

    private static JsonArray Gpu(SpawnableGroupPackage package) => package.RootGpuPrograms.Length == 0 ? [] : JsonNode.Parse(package.RootGpuPrograms)!["programs"]!.AsArray();
    private static JsonArray Cpu(SpawnableGroupPackage package) => package.RootRenderConfiguration.Length == 0 ? [] : JsonNode.Parse(package.RootRenderConfiguration)!["cpuParticles"] as JsonArray ?? [];
    private static int Sprites(SpawnableGroupPackage package) => Cpu(package).Count(draw => draw!["kind"]?.GetValue<string>() != "ribbon") + Gpu(package).Sum(program => program!["delivery"]!["rendererBindings"]!.AsArray().Count);
    private static List<JsonNode> Ribbons(SpawnableGroupPackage package) => [.. Cpu(package).Where(draw => draw!["kind"]?.GetValue<string>() == "ribbon").Select(draw => draw!)];
    private static double[][] Points(JsonNode ribbon) => [.. ribbon["inputs"]!.AsArray().Where(input => input!["id"]!.GetValue<string>().StartsWith("position", StringComparison.Ordinal))
        .Select(input => input!["defaults"]!.AsArray().Select(value => value!.GetValue<double>()).ToArray())];

    private static GraphSnapshot OnGpu(GraphSnapshot graph) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => CpuParticleSchema.IsContainer(node.Kind) ? Set(node, RunsOnSetting.ParameterId, RunsOnSetting.ParameterType, RunsOnSetting.Gpu) : node)]
    };

    // The cards of the Update of the one system.
    private static GraphSnapshot Changed(GraphSnapshot graph, Func<GraphSnapshot, GraphNodeSnapshot, GraphNodeSnapshot> node, Func<GraphSnapshot, GraphSnapshot>? stage = null) => graph with
    {
        Nodes = [.. graph.Nodes.Select(card => !CpuParticleSchema.IsContainer(card.Kind) ? card : card with
        {
            ChildGraph = card.ChildGraph! with
            {
                Nodes = [.. card.ChildGraph.Nodes.Select(item => Name(item) != "CpuParticleUpdate" ? item : item with
                {
                    ChildGraph = (stage ?? (same => same))(item.ChildGraph! with { Nodes = [.. item.ChildGraph.Nodes.Select(inner => node(item.ChildGraph, inner))] })
                })]
            }
        })]
    };

    private static string Name(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind);
    private static GraphNodeSnapshot Set(GraphNodeSnapshot node, string id, string type, object value) =>
        node with { Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != id), new(id, type, JsonSerializer.SerializeToElement(value))] };
    private static GraphNodeSnapshot Of(string type, GraphNodeSnapshot at, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
        return values.Aggregate(new GraphNodeSnapshot(at.Id, definition.Kind, type, at.X, at.Y, definition.PortType, definition.PortCategory), (node, value) => Set(node, value.Id, value.Type, value.Value));
    }

    private static bool Same(double[] a, double[] b) => a.Zip(b).All(pair => Near(pair.First, pair.Second));
    private static double Square(double value) => value * value;
    private static bool Near(double a, double b) => Math.Abs(a - b) < 1e-4;
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
