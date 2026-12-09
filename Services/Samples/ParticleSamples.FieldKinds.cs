using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// Field kinds samples (docs/design/field-kinds.md): Composite + Procedural, Simulation and Derived Fields.
// None of their Fields is tagged: each effect reads its own Fields, nothing goes out to the world.
public static partial class ParticleSamples
{
    public const string NoiseSphereSwirl = "Swirl";
    public const string VortexAir = "Air";
    public const string WebPull = "Pull";

    private const string PatternEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e21";
    private const string OperationEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e20";
    private const string SolverEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e23";
    private const string DerivedEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e22";

    // Turbulence only inside a ball: Noise (curl noise) masked by Bounds (a Primitive sphere) with Multiply, then
    // Bounds' own pull added back, so the dust churns inside the ball and drifts back when it strays.
    private static GraphSnapshot FieldNoiseSphere()
    {
        var root = new Builder();
        var dust = root.AddChild("CpuParticle", "Dust", Drifting(NoiseSphereSwirl, "In a 2.5 m ball", [2.5, 2.5, 2.5], [0, 0, 0],
                [.45, .9, 1, .9], 10, .06, .96, glowFromCapture: false),
            ("capacity", "int", 1024), ("burst", "int", 800), ("rate", "float", 0d));
        Material(root, dust);
        root.Comment("FieldNoiseSphere · Procedural Field × Primitive Field (Composite Field)\n" +
            "Noise is curl noise that flows with time. Masked multiplies it by Bounds' influence (Multiply), so it swirls only inside the 3.5 m ball; " +
            "Swirl adds Bounds' gentle pull back (Add), so dust that strays drifts back in. The dust reads Swirl. No tags: these Fields stay in this effect.\n" +
            "Preview: 60 FPS, frames 0–600.\n" +
            "Noise は時間とともに流れるカール ノイズです。Masked が Bounds の影響度を掛け（Multiply）、半径 3.5 m の球の中だけで渦を巻きます。" +
            "Swirl は Bounds の弱い引き寄せを足し（Add）、外へ出た砂ぼこりを戻します。タグが無いので、これらの Field はこのエフェクトの中だけで使われます。");
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        var noise = fields.Add("WorldFieldProcedural", "Noise", ("fieldName", "string", "Noise"), ("mode", PatternEnum, 0),
            ("strength", "float", 6d), ("frequency", "float", .6), ("octaves", "int", 2), ("speed", "float", .4));
        var bounds = fields.Add("WorldFieldPublishAttractor", "Bounds", ("fieldName", "string", "Bounds"), ("radius", "float", 3.5),
            ("strength", "float", 1.5), ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 0), ("timeShape", TimeEnum, 0));
        var masked = fields.Add("WorldFieldComposite", "Masked", ("fieldName", "string", "Masked"), ("operation", OperationEnum, 1));
        var swirl = fields.Add("WorldFieldComposite", NoiseSphereSwirl, ("fieldName", "string", NoiseSphereSwirl), ("operation", OperationEnum, 0));
        fields.Wire(noise, masked, "a", "field");
        fields.Wire(bounds, masked, "b", "field");
        fields.Wire(masked, swirl, "a", "field");
        fields.Wire(bounds, swirl, "b", "field");
        return WithChild(graph, fieldLayer.Id, fields.Graph);
    }

    // A vortex ring: Jet pushes along +X (a Procedural Gradient, uniform past its end) only inside Nozzle, a
    // small Primitive sphere that lasts 0.4 s (Burst). Air, a Fluid Simulation Field, takes that push into its
    // grid and keeps it divergence-free, so the puff rolls up into a ring that travels on and slowly fades.
    private static GraphSnapshot FieldVortexPuff()
    {
        var root = new Builder();
        var dust = root.AddChild("CpuParticle", "Smoke", Drifting(VortexAir, "On a 0.6 m sphere", [.6, .6, .6], [-1.5, 0, 0],
                [.9, .9, 1, .8], 8, .07, .94, glowFromCapture: false),
            ("capacity", "int", 1024), ("burst", "int", 700), ("rate", "float", 0d));
        Material(root, dust);
        root.Comment("FieldVortexPuff · Simulation Field (Fluid) driven by a Composite Field\n" +
            "Jet pushes along +X; Puff keeps it only inside Nozzle, a 1.2 m Primitive sphere that lasts 0.4 s (Multiply). " +
            "Air is a Fluid Simulation Field (a 6 × 4 × 4 m grid of 0.25 m cells) driven by Puff: it carries the push on and keeps it divergence-free, " +
            "so the smoke rolls up into a vortex ring that travels along +X and fades over a few seconds.\nPreview: 60 FPS, frames 0–300.\n" +
            "Jet は +X へ押し、Puff はそれを 0.4 秒だけの小さな球 Nozzle の中に限ります（Multiply）。Air は Puff で動く Fluid のシミュレーション Field です。" +
            "押された空気は渦の輪になって +X へ進み、数秒で消えていきます。");
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        var jet = fields.Add("WorldFieldProcedural", "Jet", ("fieldName", "string", "Jet"), ("mode", PatternEnum, 1), ("strength", "float", 60d),
            ("offset", "vector3", new double[] { -100, 0, 0 }), ("end", "vector3", new double[] { .001, 0, 0 }));
        var nozzle = fields.Add("WorldFieldPublishAttractor", "Nozzle", ("fieldName", "string", "Nozzle"), ("radius", "float", 1.2),
            ("strength", "float", 0d), ("offset", "vector3", new double[] { -1.5, 0, 0 }), ("coreShape", ShapeEnum, 0),
            ("forceMode", PushEnum, 0), ("timeShape", TimeEnum, 1), ("duration", "float", .4));
        var puff = fields.Add("WorldFieldComposite", "Puff", ("fieldName", "string", "Puff"), ("operation", OperationEnum, 1));
        var air = fields.Add("WorldFieldSimulation", VortexAir, ("fieldName", "string", VortexAir), ("solver", SolverEnum, 1),
            ("extent", "vector3", new double[] { 3, 2, 2 }), ("cell", "float", .25), ("decay", "float", 3d), ("diffusion", "float", .05),
            ("strength", "float", 4d));
        fields.Wire(jet, puff, "a", "field");
        fields.Wire(nozzle, puff, "b", "field");
        fields.Wire(puff, air, "source", "field");
        return WithChild(graph, fieldLayer.Id, fields.Graph);
    }

    // CpuPointSetTopology's Web, read back as a Field: Pull (a Derived Field from the topology) draws the dust
    // around the ball onto Web's lines.
    private static GraphSnapshot FieldWebLines()
    {
        var graph = PointSetTopology(root =>
        {
            var dust = root.AddChild("CpuParticle", "Dust", Drifting(WebPull, "On a 2 m sphere", [2, 2, 2], [0, 0, 0],
                    [1, .75, .4, .9], 8, .04, .92, glowFromCapture: false),
                ("capacity", "int", 1024), ("burst", "int", 600), ("rate", "float", 0d));
            Material(root, dust);
            root.Comment("FieldWebLines · Derived Field from a topology\n" +
                "As in CpuPointSetTopology, the Topology graph joins the Shell sphere's points into the topology Web. Pull is a Derived Field from Web: " +
                "it pulls toward the nearest line (Direction × Strength × Influence within 1.5 m), so the dust around the ball gathers onto the web.\n" +
                "Preview: 60 FPS, frames 0–300.\n" +
                "CpuPointSetTopology と同じく、Topology グラフが球 Shell の点をつないでトポロジー Web を作ります。Pull は Web から作る Derived Field で、" +
                "1.5 m 以内なら最寄りの線へ引き寄せるので、球のまわりの砂ぼこりがクモの巣に集まります。");
        });
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldDerived", WebPull, ("fieldName", "string", WebPull), ("source", DerivedEnum, 1),
            ("topology", "string", PointSetTopologyName), ("radius", "float", 1.5), ("strength", "float", 8d));
        return WithChild(graph, fieldLayer.Id, fields.Graph);
    }
}
