using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #370, #287: effects for a range and for a moment of an animation: the trail of a blade while it swings, and the dust of a step.
public static partial class ParticleSamples
{
    public const string SwordTrailName = "SwordTrail", FootstepDustName = "FootstepDust";

    private const string BladeTopology = "Blade";
    // The middle of the ribbon is the way of the tip, so the edge of the trail is as round as that way. The half beyond the tip stays empty.
    // A ribbon stands square to its way, not exactly along the blade: wider than the tightest bend of the tip is round (0.54 m here), it would fold.
    private const double BladeLength = .9, RibbonWidth = 2 * .5;
    // Metres a second of the tip: slower than the first there is no trail, from the second on it is as wide and bright as it can be.
    private const double SlowTip = 10, FastTip = 60;

    // 1 along the way of the tip (the middle), falling off toward the hand, nothing on the other side, and gone at the oldest point: white, so it draws the particle's colour.
    private static readonly ProceduralRecipe BladeMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations =
        [
            Pixel(4, 0, 0, [0, -2, 2]), Pixel(27, 1, 0, [0, 0, 0, 0, 1, 1, 1, 1, 0, .88f]), Pixel(23, 2, 0, [1.2f]),
            Pixel(27, 1, 0, [1, 1, 1, 1, 0, 0, 0, 0, .66f, 1]), Pixel(18, 3, 4, []),
            Pixel(4, 0, 0, [1, 0, 0]), Pixel(27, 6, 0, [0, 0, 0, 0, 1, 1, 1, 1, 0, .9f]), Pixel(23, 7, 0, [1.4f]), // 8: 1 at the blade
            Pixel(18, 5, 8, []), Pixel(24, 9, 0, []), Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(29, 11, 10, [])
        ],
        OutputRegister = 12, Blend = "additive", DoubleSided = true
    };

    private static GraphSnapshot SwordTrail()
    {
        var root = new Builder();
        // One particle is born at the tip of the blade in each frame and stays there. Its size is the width of the ribbon.
        var blade = AddLayer(root, new Layer("Blade")
        {
            Capacity = 64, Rate = 240, Shape = EmitShape.Sphere, ShapeSize = [.0001], ShapeCenter = [0, 0, BladeLength / 2], Life = (.24, .24), Size = [RibbonWidth, RibbonWidth],
            Alpha = [(0, 1), (.35, .75), (1, 0)]
        });
        AddLayer(root, new Layer("Sparks from the blade")
        {
            Rate = 70, Shape = EmitShape.Box, ShapeSize = [.03, .03, BladeLength / 2], VelocitySpread = [.5, .5, .5], Life = (.15, .4),
            Size = [.012, .07], Gravity = [0, -2, 0], Drag = 2, ColorStart = [2.5, 3.5, 5, 1], ColorEnd = [.4, .9, 3, 1],
            Alpha = [(0, 1), (.6, 1), (1, 0)], AlongVelocity = true
        });
        root.Comment("SwordTrail · for a range of an animation (Finish at its end)\nPut the effect at the middle of the blade, with the " +
            "blade along its Z axis (the tip at 0.45 m). While it plays, a particle is born at the tip in each frame (240 a second at most) and keeps the direction of the blade in its color; the Topology Graph joins them in birth order, Interpolate makes the line round " +
            "between the frames, and a CPU Ribbon Renderer draws them with the way of the tip in its middle: the half toward the hand is up to 0.5 m wide, and the material leaves the other half empty. Its Render Graph takes the direction out of the color again, lays the ribbon along the blade with it (Normal), and gives the ribbon its real color. " +
            "So every swing fits, in any direction.\nThe speed of the tip gives the width and the brightness: the trail begins and ends as nothing, always at the tip. For slower or faster swings, change Low and High of 'Strength of the trail' (metres a second). At Finish nothing new is born and the trail runs out in 0.24 s.\n" +
            "アニメーションの区間に置くエフェクトです（終わりで Finish）。刃の真ん中に、刃を Z 軸に合わせて付けます（先端は 0.45 m）。再生中はフレームごとに 1 粒が先端に生まれ（1 秒に最大 240 粒）、刃の向きを色に入れて持ちます。" +
            "Topology Graph が生まれた順につなぎ、Interpolate がフレームの間の線を丸くし、CPU Ribbon Renderer が剣先の道を真ん中にして描きます。手元側の半分は最大 0.5 m の幅で、反対側の半分はマテリアルが空にします。Render Graph は色から向きを取り出し、リボンを刃に沿わせ（Normal）、本当の色を付けます。だから、どの向きの振りにも合います。\n先端の速さが幅と明るさを決めます。軌跡は先端で無から始まり、無で終わります。もっと遅い振りや速い振りには、「Strength of the trail」の Low と High（毎秒何 m か）を変えてください。" +
            "Finish のあとは新しい粒が生まれず、軌跡は 0.24 秒で消えます。");
        var strength = StrengthOfTheTip(root);
        var graph = WithStrength(KeepingDirection(OneBirthPerFrame(WithoutSprite(root.Graph, blade), blade), blade), blade, strength);
        var ribbon = new Builder();
        ribbon.Add(RibbonRendererSchema.CpuKindName, "Blade ribbon", (TopologyLayer.DrawParameter, "string", BladeTopology));
        var card = ribbon.Graph.Nodes.Single();
        card = card with { ChildGraph = AlongTheBlade(card.Kind) };
        graph = WithRuleRibbon(graph, blade, BladeTopology, rules =>
        {
            var chain = rules.Add(TopologyLayer.ChainKind.Value, "Join in birth order");
            var round = rules.Add(TopologyLayer.InterpolateKind.Value, "Round between the points", ("pieces", "int", 32));
            rules.Wire(chain, round, TopologyLayer.DrawPort);
            return round;
        }, card);
        var flow = graph.Nodes.Single(node => node.Id == blade).ChildGraph!;
        var pin = flow.Connections.Single(edge => edge.TargetNodeId == card.Id && edge.TargetPortId == RendererInputs.MaterialPort).SourceNodeId;
        var material = new Builder();
        var id = ProceduralNode(material, "ProceduralMaterial", "Blade material", BladeMaterial);
        return graph with
        {
            Nodes = [.. graph.Nodes, .. material.Graph.Nodes],
            Connections = [.. graph.Connections, new(id, blade, CpuParticleSchema.PortId(pin), "value")]
        };
    }

    // How fast the tip came from its place of the frame before, as 0 to 1. In the first frame there is no place before it: 0.
    private static Guid StrengthOfTheTip(Builder root)
    {
        var tip = root.Add("TransformPoint", "Tip of the blade", ("point", "vector3", new[] { 0, 0, BladeLength / 2 }));
        root.Wire(root.Add("OwnerMatrix", "Where the blade is"), tip, "matrix", "value");
        var before = root.Add("PreviousValue", "Tip in the frame before", ("valueType", TemporalValueSchema.TypeParameter, Array.IndexOf(TemporalValueSchema.Types, "FloatX3")));
        root.Wire(tip, before, "value", "value");
        var way = root.Add("SubtractVector3", "Way of the tip");
        root.Wire(tip, way, "a", "value");
        root.Wire(before, way, "b", "value");
        var length = root.Add("LengthVector3", "Length of the way");
        root.Wire(way, length, "a");
        var time = root.Add("Max", "Time of the frame", ("b", "float", .001));
        root.Wire(root.Add("DeltaTime", "Delta Time"), time, "a", "value");
        var speed = root.Add("Divide", "Speed of the tip");
        root.Wire(length, speed, "a", "value");
        root.Wire(time, speed, "b", "value");
        var strength = root.Add("Smoothstep", "Strength of the trail", ("b", "float", SlowTip), ("c", "float", FastTip));
        root.Wire(speed, strength, "a");
        return strength;
    }

    // A particle keeps the strength of its birth in its size.
    private static GraphSnapshot WithStrength(GraphSnapshot graph, Guid particleId, Guid strength)
    {
        var pin = Guid.Empty;
        var flow = graph.Nodes.Single(node => node.Id == particleId).ChildGraph!;
        flow = flow with { Nodes = [.. flow.Nodes.Select(stage => CpuParticleSchema.Name(stage.Kind) switch
        {
            "CpuParticleSpawn" => WithSize(stage, nodes =>
            {
                pin = nodes.Add("CpuParticleInputFloat", "Strength");
                var width = nodes.Add("Multiply", "Width of the ribbon", ("b", "float", RibbonWidth));
                nodes.Wire(pin, width, "a");
                var size = nodes.Add("ComposeVector2", "Size");
                nodes.Wire(width, size, "x");
                nodes.Wire(width, size, "y");
                return (size, "value");
            }),
            "CpuParticleUpdate" => WithSize(stage, nodes => (nodes.Add("CpuParticleAttributesInput", "Size of its birth"), "size")),
            _ => stage
        })] };
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Id == particleId ? node with { ChildGraph = flow } : node)],
            Connections = [.. graph.Connections, new(strength, particleId, CpuParticleSchema.PortId(pin), "value")]
        };
    }

    private static GraphNodeSnapshot WithSize(GraphNodeSnapshot stage, Func<Builder, (Guid Node, string Port)> make)
    {
        var graph = stage.ChildGraph!;
        var output = graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput").Id;
        var nodes = new Builder();
        var (size, port) = make(nodes);
        nodes.Wire(size, output, "size", port);
        return stage with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, .. nodes.Graph.Nodes.Select(node => node with { Y = node.Y + 1500 })],
                Connections = [.. graph.Connections.Where(edge => !(edge.TargetNodeId == output && edge.TargetPortId == "size")), .. nodes.Graph.Connections]
            }
        };
    }

    // The color of a particle has no use before it is drawn: red, green and blue hold where the blade points, alpha how much is left of the trail.
    private static GraphSnapshot KeepingDirection(GraphSnapshot graph, Guid particleId) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Id != particleId ? node : node with
        {
            ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(stage => CpuParticleSchema.Name(stage.Kind) switch
            {
                "CpuParticleSpawn" => WithColor(stage, (nodes, _) =>
                {
                    var along = nodes.Add("TransformDirection", "Where the blade points", ("direction", "vector3", new double[] { 0, 0, 1 }));
                    nodes.Wire(nodes.Add("CpuParticleEmitterInput", "Emitter input"), along, "matrix", "matrix");
                    var color = nodes.Add("Vector3ToVector4", "Direction and alpha 1", ("fill", "float", 1d));
                    nodes.Wire(along, color, "a", "value");
                    return (color, null);
                }),
                "CpuParticleUpdate" => WithColor(stage, (nodes, faded) =>
                {
                    var before = nodes.Add("BreakVector4", "Direction");
                    nodes.Wire(Vector(nodes, nodes.Add("CpuParticleAttributesInput", "Particle attributes"), "color"), before, "a");
                    var now = nodes.Add("BreakVector4", "Alpha over life");
                    nodes.Wire(Vector(nodes, faded.SourceNodeId, faded.SourcePortId), now, "a");
                    var color = nodes.Add("ComposeVector4", "Direction and alpha");
                    foreach (var (from, to) in new[] { ("x", "r"), ("y", "g"), ("z", "b") }) nodes.Wire(before, color, to, from);
                    nodes.Wire(now, color, "a", "w");
                    return (color, "value");
                }),
                _ => stage
            })] }
        })]
    };

    // A stage whose output gets another color. make(nodes, the wire that the color has now) adds nodes and returns the vector.
    private static GraphNodeSnapshot WithColor(GraphNodeSnapshot stage, Func<Builder, GraphConnectionSnapshot, (Guid Node, string? Port)> make)
    {
        var graph = stage.ChildGraph!;
        var output = graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput").Id;
        var wire = graph.Connections.Single(edge => edge.TargetNodeId == output && edge.TargetPortId == "color");
        var nodes = new Builder();
        var (vector, port) = make(nodes, wire);
        var color = nodes.Add("Vector4ToColor", "Color");
        nodes.Wire(vector, color, "a", port);
        nodes.Wire(color, output, "color");
        return stage with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, .. nodes.Graph.Nodes.Select(node => node with { Y = node.Y + 900 })],
                Connections = [.. graph.Connections.Where(edge => edge != wire), .. nodes.Graph.Connections]
            }
        };
    }

    private static Guid Vector(Builder nodes, Guid color, string? port)
    {
        var vector = nodes.Add("ColorToVector4", "Color as a vector");
        nodes.Wire(color, vector, "a", port);
        return vector;
    }

    // The Render Graph of the blade's ribbon. At full strength the ribbon is as wide as the blade is long. It lies on the blade: its width runs along Tangent x Normal,
    // and with Normal = blade x Tangent that is the blade itself, as far as it stands across the way.
    private static GraphSnapshot AlongTheBlade(GraphNodeKind card)
    {
        var render = RenderGraphSchema.CreateDefault(card);
        var particle = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind).Id;
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind).Id;
        var nodes = new Builder();
        var kept = Vector(nodes, particle, "color");
        var blade = nodes.Add("Vector4ToVector3", "Where the blade points");
        nodes.Wire(kept, blade, "a");
        var normal = nodes.Add("CrossVector3", "Across the blade and the way"); // in this order the bright edge runs along the tip
        nodes.Wire(particle, normal, "a", "tangent");
        nodes.Wire(blade, normal, "b");
        nodes.Wire(normal, output, "normal", "value");
        var left = nodes.Add("BreakVector4", "What is left");
        nodes.Wire(kept, left, "a");
        var size = nodes.Add("BreakVector2", "Width");
        nodes.Wire(particle, size, "a", "size");
        var strength = nodes.Add("Divide", "Strength", ("b", "float", RibbonWidth));
        nodes.Wire(size, strength, "a", "x");
        var alpha = nodes.Add("Multiply", "Alpha");
        nodes.Wire(left, alpha, "a", "w");
        nodes.Wire(strength, alpha, "b");
        var tint = nodes.Add("LerpVector4", "Color of the trail", ("a", "vector4", new[] { .12, .35, 1.8, 1 }), ("b", "vector4", new[] { .7, 1.4, 3.4, 1 }));
        nodes.Wire(left, tint, "c", "w");
        var parts = nodes.Add("BreakVector4", "Red, green, blue");
        nodes.Wire(tint, parts, "a", "value");
        var color = nodes.Add("ComposeVector4", "Color and alpha");
        foreach (var (from, to) in new[] { ("x", "r"), ("y", "g"), ("z", "b") }) nodes.Wire(parts, color, to, from);
        nodes.Wire(alpha, color, "a");
        var drawn = nodes.Add("Vector4ToColor", "Color");
        nodes.Wire(color, drawn, "a", "value");
        nodes.Wire(drawn, output, "color");
        return render with
        {
            Nodes = [.. render.Nodes, .. nodes.Graph.Nodes.Select(node => node with { Y = node.Y + 500 })],
            Connections = [.. render.Connections.Where(edge => !(edge.TargetNodeId == output && edge.TargetPortId == "color")), .. nodes.Graph.Connections]
        };
    }

    // In a game slower than the rate, several particles would be born where the blade is in that frame, and the ribbon would fold there.
    // The one of each frame stands at the blade itself and not on its way there, or the ribbon would end behind it (#437).
    private static GraphSnapshot OneBirthPerFrame(GraphSnapshot graph, Guid particleId) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Id != particleId ? node : node with
        {
            Parameters = [.. node.Parameters?.Where(value => value.Id != BirthSpreadSetting.ParameterId) ?? [], new(BirthSpreadSetting.ParameterId, "bool", System.Text.Json.JsonSerializer.SerializeToElement(false))],
            ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(stage => ParticleEmission.IsStage(stage.Kind) ? Limited(stage) : stage)] }
        })]
    };

    private static GraphNodeSnapshot Limited(GraphNodeSnapshot stage)
    {
        var emission = stage.ChildGraph!;
        var rate = emission.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "EmitterRate");
        var most = rate.Parameters!.Single(value => value.Id == "rate").Value.GetDouble();
        var frame = ParticleEmission.Node("EmitterContext", Guid.NewGuid(), -1400, 40);
        var time = ParticleEmission.Node("Max", Guid.NewGuid(), -920, 40, ("b", .004)) with { Name = "Time of the frame" }; // 0 in the first one
        // A little more than one, so that no rounding leaves a frame without its particle; a second one would come after 100 frames, a cut has 34 at most.
        var once = ParticleEmission.Node("Divide", Guid.NewGuid(), -440, 40, ("a", 1.01)) with { Name = "One a frame" };
        var limited = ParticleEmission.Node("Min", Guid.NewGuid(), 40, 40, ("b", most)) with { Name = "Particles a second" };
        return stage with
        {
            ChildGraph = new([.. emission.Nodes, frame, time, once, limited], [.. emission.Connections,
                new(frame.Id, time.Id, "a", "deltaTime"), new(time.Id, once.Id, "b", "value"), new(once.Id, limited.Id, "a"),
                new(limited.Id, rate.Id, "rate", "value")])
        };
    }

    // The particle of a layer without its sprite, and without the texture and material that only the sprite used.
    private static GraphSnapshot WithoutSprite(GraphSnapshot graph, Guid particleId)
    {
        var particle = graph.Nodes.Single(node => node.Id == particleId);
        var flow = particle.ChildGraph!;
        var gone = flow.Nodes.Where(node => node.Kind.Value is "CpuParticleSpriteDraw" or "CpuParticleInputMaterial").Select(node => node.Id).ToHashSet();
        var bare = particle with
        {
            ChildGraph = flow with
            {
                Nodes = [.. flow.Nodes.Where(node => !gone.Contains(node.Id))],
                Connections = [.. flow.Connections.Where(edge => !gone.Contains(edge.SourceNodeId) && !gone.Contains(edge.TargetNodeId))]
            }
        };
        var unused = new HashSet<Guid>();
        for (var wires = graph.Connections.Where(edge => edge.TargetNodeId == particleId).ToArray(); wires.Length > 0;
             wires = [.. graph.Connections.Where(edge => unused.Contains(edge.TargetNodeId) && !unused.Contains(edge.SourceNodeId))])
            unused.UnionWith(wires.Select(edge => edge.SourceNodeId));
        return graph with
        {
            Nodes = [.. graph.Nodes.Where(node => !unused.Contains(node.Id)).Select(node => node.Id == particleId ? bare : node)],
            Connections = [.. graph.Connections.Where(edge => !unused.Contains(edge.SourceNodeId))]
        };
    }

    private static GraphSnapshot FootstepDust()
    {
        var root = new Builder();
        AddLayer(root, new Layer("Dust")
        {
            Capacity = 64, Burst = 24, Shape = EmitShape.GroundCircle, ShapeSize = [.07], ShapeCenter = [0, .04, 0], RadialSpeed = (.35, .9),
            Velocity = [0, .25, 0], VelocitySpread = [.05, .1, .05], Life = (.5, .95), Size = [.25, .25], SizeRandom = .35,
            SizeOverLife = (.5, 2.1), Drag = 4, Gravity = [0, .1, 0], ColorStart = [.95, .82, .66, 1], ColorEnd = [1, .92, .8, 1],
            Alpha = [(0, 0), (.08, 1), (.45, .7), (1, 0)], Additive = false, Texture = Look.Smoke
        });
        AddLayer(root, new Layer("Grit")
        {
            Capacity = 32, Burst = 7, Shape = EmitShape.GroundCircle, ShapeSize = [.06], ShapeCenter = [0, .02, 0], RadialSpeed = (.3, .8),
            Velocity = [0, .9, 0], VelocitySpread = [.1, .3, .1], Life = (.2, .3), Size = [.02, .02], SizeRandom = .4,
            Gravity = [0, -9.81, 0], ColorStart = [.25, .2, .16, 1], ColorEnd = [.25, .2, .16, 1], Alpha = [(0, 1), (.85, 1), (1, 0)], Additive = false
        });
        root.Comment("FootstepDust · for one moment of an animation (one shot)\nPlace it on the ground under the foot, at the moment the foot " +
            "comes down. A few soft puffs move out along the ground and a little grit jumps up. The effect ends by itself.\n" +
            "アニメーションの一瞬に置くエフェクトです（1 回だけ）。足が着く瞬間に、足の下の地面に置きます。柔らかい土煙が地面に沿って広がり、小さな砂が跳ねます。エフェクトは自分で終わります。");
        return root.Graph with { AutoDestroyWhenIdle = true };
    }
}
