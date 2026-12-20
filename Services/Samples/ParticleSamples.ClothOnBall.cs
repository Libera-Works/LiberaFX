using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;

namespace LiberaFx.Services.Samples;

// #193 CpuConstraintClothOnBall (docs/site/constraints.md): a loose 28 x 28 cloth falls on a ball and a floor, two
// Constraint Shape cards above the Constraint Solver in the particle's Constraint graph. The links are those of CpuConstraintCloth, drawn by a
// CPU Ribbon Renderer. A Direct Draw shows the ball; the cards are constants of the world, so it is not moved by the owner.
public static partial class ParticleSamples
{
    public const string ClothOnBallName = "CpuConstraintClothOnBall";
    private const int LooseSide = 28;
    private const double LooseSpacing = .0625, BallRadius = .4375;
    private static readonly double[] BallCenter = [0, .5, 0];
    private const double LooseHeight = 1.125;

    private static GraphSnapshot ClothOnBall()
    {
        var root = new Builder();
        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", LooseClothSpawn());
        particle.AddChild("CpuParticleUpdate", "Update", LooseClothUpdate());
        var inputMat = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Procedural glow", ("assetPath", "string", ""),
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
        particle.Wire(inputMat, draw, "material", "value");
        var system = root.AddChild("CpuParticle", "Cloth", particle.Graph,
            ("capacity", "int", LooseSide * LooseSide), ("burst", "int", LooseSide * LooseSide), ("rate", "float", 0d));
        var texture = root.Add("ProceduralTexture", "Glow texture");
        var material = root.Add("ProceduralMaterial", "Glow material", ("blend", "string", "additive"));
        root.Wire(texture, material, "texture0", "value");
        root.Wire(material, system, CpuParticleSchema.PortId(inputMat), "value");

        var ball = root.AddProcedural("ProceduralModel", "Ball model", new ProceduralRecipe
        {
            Shape = 11, Size = [2 * (float)BallRadius, 2 * (float)BallRadius, 2 * (float)BallRadius], SegmentsU = 48, SegmentsV = 24, PivotMode = 0
        });
        // A glow, darker below: additive, so the cloth shows in front of it and through it in any draw order.
        var paint = root.AddProcedural("ProceduralMaterial", "Ball material", ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Blend = "additive", Emission = 1,
            Operations = [Pixel(4, 0, 0, [0, 1, 0]), Pixel(27, 1, 0, [.03f, .01f, .005f, 1, .4f, .15f, .05f, 1, 0, 1])], OutputRegister = 2
        });
        var ballDraw = root.AddChild(DirectDrawSchema.KindName, "Ball", DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        root.Wire(ball, ballDraw, modelPin, "value");
        root.Wire(paint, ballDraw, materialPin, "value");
        root.Wire(root.Add("Transform", "Ball placement", ("position", "vector3", BallCenter)), ballDraw, "drawMatrix", "value");
        root.Comment("CpuConstraintClothOnBall · Constraint Shape → Constraint Solver → CPU particles (#193)\n" +
            "784 particles are born as a level 28 × 28 sheet, 1.1 m up, and no point is pinned. In the particle's Constraint graph, two Constraint Shape cards stand above Cloth solver: Ball (Sphere) and Floor (Plane). The solver holds every linked particle out of both in each iteration, so the cloth lies on the ball, folds and rests on the floor. Collide radius keeps it 2 cm off the shapes, and Collide friction stops it from sliding away. The cards hold constants of the world: play the effect at the origin, where the Direct Draw Ball shows the ball as a glow. To move the ball, change both. Preview: 60 FPS, frames 0–300.\n" +
            "784 個の粒が高さ 1.1 m に 28 × 28 の水平な布として生まれます。固定した点はありません。パーティクルの Constraint グラフでは、Cloth solver の上に Constraint Shape のカードを 2 枚置いています。Ball（球）と Floor（平面）です。Solver は反復のたびに、つながった粒をどちらの形からも外へ出すので、布は球にかぶさり、ひだを作って床に着きます。Collide radius で形から 2 cm 離し、Collide friction で滑り落ちないようにしています。カードの値はワールドの定数なので、エフェクトは原点で再生してください。Direct Draw の Ball がその場所に光る球を描きます。球を動かすときは両方を変えてください。");
        return WithLooseTopologies(root.Graph, system);
    }

    private static GraphSnapshot LooseClothSpawn()
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var input = spawn.Add("CpuParticleAttributesInput", "Particle ID");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        var index = spawn.Add("Subtract", "Spawn index (ID − 1)", ("b", "float", 1d));
        spawn.Wire(input, index, "a", "id");
        var column = spawn.Add("Modulo", "Column", ("b", "float", (double)LooseSide));
        spawn.Wire(index, column, "a");
        var rowStart = spawn.Add("Subtract", "Index − column");
        spawn.Wire(index, rowStart, "a");
        spawn.Wire(column, rowStart, "b", "value");
        var row = spawn.Add("Divide", "Row", ("b", "float", (double)LooseSide));
        spawn.Wire(rowStart, row, "a");
        const double half = (LooseSide - 1) * LooseSpacing / 2;
        var x = spawn.Add("Mad", "Across", ("b", "float", LooseSpacing), ("c", "float", -half));
        spawn.Wire(column, x, "a", "value");
        var z = spawn.Add("Mad", "Along", ("b", "float", LooseSpacing), ("c", "float", -half));
        spawn.Wire(row, z, "a");
        var place = spawn.Add("ComposeVector3", "Place", ("y", "float", LooseHeight));
        spawn.Wire(x, place, "x", "value");
        spawn.Wire(z, place, "z", "value");
        var emitter = spawn.Add("CpuParticleEmitterInput", "Emitter input");
        var moved = spawn.Add("TransformPoint", "Move with the emitter");
        spawn.Wire(place, moved, "point", "value");
        spawn.Wire(emitter, moved, "matrix", "matrix");
        spawn.Wire(moved, output, "position", "value");
        spawn.Wire(spawn.Add("Float", "Particle lifetime", ("value", "float", 600d)), output, "life");
        spawn.Wire(spawn.Add("FloatX2", "Glow diameter", ("value", "vector2", new[] { .03, .03 })), output, "size");
        spawn.Wire(spawn.Add("Color", "Tint", ("value", "color", new[] { .35, .75, 1, 1 })), output, "color");
        return spawn.Graph;
    }

    private static GraphSnapshot LooseClothUpdate()
    {
        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var gravity = update.Add("FloatX3", "Gravity", ("value", "vector3", new[] { 0, -9.81, 0 }));
        var motion = update.Add("CpuParticleIntegrateMotion", "Velocity + gravity");
        update.Wire(input, motion, "position", "position");
        update.Wire(input, motion, "velocity", "velocity");
        update.Wire(input, motion, "delta", "stepDelta");
        update.Wire(gravity, motion, "acceleration");
        var output = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, output, "signal", "then");
        update.Wire(motion, output, "position", "position");
        update.Wire(motion, output, "velocity", "velocity");
        return update.Graph;
    }

    // The particle's Constraint graph: the ball and the floor above the solver.
    private static GraphSnapshot LooseClothCards()
    {
        var cards = new Builder();
        var ball = cards.Add("CpuParticleConstraintShape", "Ball", ("shape", "string", "sphere"), ("center", "vector3", BallCenter), ("radius", "float", BallRadius));
        var floor = cards.Add("CpuParticleConstraintShape", "Floor", ("shape", "string", "plane"));
        var solver = cards.Add("CpuParticleConstraintSolver", "Cloth solver", ("stretchTopology", "string", ClothLinks),
            ("bendTopology", "string", ClothBend), ("iterations", "int", 16), ("substeps", "int", 2), ("bendCompliance", "float", .0005),
            ("damping", "float", .02), ("collideRadius", "float", .02), ("collideFriction", "float", .6));
        cards.Wire(ball, floor, "shapes");
        cards.Wire(floor, solver, "shapes");
        return cards.Graph;
    }

    // The two link topologies of CpuConstraintCloth, with ◆ Cloth links drawn as thin lines.
    private static GraphSnapshot WithLooseTopologies(GraphSnapshot graph, Guid particleId)
    {
        var withTopology = WithLinkTopologies(WithConstraintCards(graph.Nodes.Single(node => node.Id == particleId), LooseClothCards()), [(ClothLinks, 1), (ClothBend, 2)], 0, LooseSide);
        var lines = new Builder();
        lines.Add(RibbonRendererSchema.CpuKindName, "CPU Ribbon Renderer", (TopologyLayer.DrawParameter, "string", ClothLinks), ("width", "float", .016d));
        var child = withTopology.ChildGraph!;
        var updated = withTopology with
        {
            ChildGraph = Builder.WithRendererInputs(child with { Nodes = [.. child.Nodes, lines.Graph.Nodes.Single() with { X = 720, Y = 600 }] })
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == particleId ? updated : node).ToArray() };
    }
}
