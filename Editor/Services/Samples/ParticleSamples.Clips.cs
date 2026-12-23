using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #370, #287: effects for a range and for a moment of an animation: the trail of a blade while it swings, and the dust of a step.
public static partial class ParticleSamples
{
    public const string SwordTrailName = "SwordTrail", FootstepDustName = "FootstepDust";

    private const string BladeTopology = "Blade";
    private const double BladeLength = .9;

    // 1 along the edge that the tip draws, falling off toward the hand, and gone at the oldest point: white, so it draws the particle's colour.
    private static readonly ProceduralRecipe BladeMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations =
        [
            Pixel(4, 0, 0, [0, -1, 1]), Pixel(27, 1, 0, [0, 0, 0, 0, 1, 1, 1, 1, .05f, .92f]), Pixel(23, 2, 0, [2.4f]),
            Pixel(27, 1, 0, [1, 1, 1, 1, 0, 0, 0, 0, .8f, 1]), Pixel(18, 3, 4, []),
            Pixel(4, 0, 0, [1, 0, 0]), Pixel(27, 6, 0, [0, 0, 0, 0, 1, 1, 1, 1, 0, .9f]), Pixel(23, 7, 0, [1.4f]), // 8: 1 at the blade
            Pixel(18, 5, 8, []), Pixel(24, 9, 0, []), Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(29, 11, 10, [])
        ],
        OutputRegister = 12, Blend = "additive", DoubleSided = true
    };

    private static GraphSnapshot SwordTrail()
    {
        var root = new Builder();
        // One particle is born at the middle of the blade in each step and stays there. Its size is the length of the blade.
        var blade = AddLayer(root, new Layer("Blade")
        {
            Capacity = 64, Rate = 60, Shape = EmitShape.Sphere, ShapeSize = [.0001], Life = (.24, .24), Size = [BladeLength, BladeLength],
            ColorStart = [.7, 1.4, 3.4, 1], ColorEnd = [.12, .35, 1.8, 1], Alpha = [(0, 1), (.35, .75), (1, 0)]
        });
        AddLayer(root, new Layer("Sparks from the blade")
        {
            Rate = 70, Shape = EmitShape.Box, ShapeSize = [.03, .03, BladeLength / 2], VelocitySpread = [.5, .5, .5], Life = (.15, .4),
            Size = [.012, .07], Gravity = [0, -2, 0], Drag = 2, ColorStart = [2.5, 3.5, 5, 1], ColorEnd = [.4, .9, 3, 1],
            Alpha = [(0, 1), (.6, 1), (1, 0)], AlongVelocity = true
        });
        root.Comment("SwordTrail · for a range of an animation (Finish at its end)\nPut the effect at the middle of the blade, with the " +
            "blade along its Z axis. While it plays, a particle is born there in each frame (60 a second at most); the Topology Graph joins them in birth order, Interpolate makes the line round, and " +
            "a CPU Ribbon Renderer draws them as wide as the blade is long, flat in the plane of the swing: Ribbon Facing with the Fixed " +
            "axis (0, 1, 0) fits a level swing from the right to the left; (0, -1, 0) one from the left to the right. At Finish nothing new is born and the trail runs out in 0.24 s.\n" +
            "アニメーションの区間に置くエフェクトです（終わりで Finish）。刃の真ん中に、刃を Z 軸に合わせて付けます。再生中はフレームごとに 1 粒がそこに生まれ（1 秒に最大 60 粒）、" +
            "Topology Graph が生まれた順につなぎ、Interpolate が線を丸くし、CPU Ribbon Renderer が刃の長さの幅で、振る面に沿って描きます。Ribbon Facing の固定の軸 (0, 1, 0) は右から左への水平の振りに合います。左から右へ振るときは (0, -1, 0) にします。" +
            "Finish のあとは新しい粒が生まれず、軌跡は 0.24 秒で消えます。");
        var graph = OneBirthPerFrame(WithoutSprite(root.Graph, blade), blade);
        var ribbon = new Builder();
        ribbon.Add(RibbonRendererSchema.CpuKindName, "Blade ribbon", (TopologyLayer.DrawParameter, "string", BladeTopology));
        var card = ribbon.Graph.Nodes.Single();
        card = card with { ChildGraph = RenderGraphPresets.Apply(card.Kind, card.ChildGraph, RenderGraphPresets.AlongGround, [0, 1, 0]) };
        graph = WithRuleRibbon(graph, blade, BladeTopology, rules =>
        {
            var chain = rules.Add(TopologyLayer.ChainKind.Value, "Join in birth order");
            var round = rules.Add(TopologyLayer.InterpolateKind.Value, "Round between the points", ("pieces", "int", 4));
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

    // In a game slower than the rate, several particles would be born where the blade is in that frame, and the ribbon would fold there.
    private static GraphSnapshot OneBirthPerFrame(GraphSnapshot graph, Guid particleId) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Id != particleId ? node : node with
        {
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
        var once = ParticleEmission.Node("Divide", Guid.NewGuid(), -440, 40, ("a", .999)) with { Name = "One a frame" }; // never 2 by rounding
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
