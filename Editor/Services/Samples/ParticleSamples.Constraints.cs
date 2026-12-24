using LiberaFx.Services.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #108, #193 Constraint Solver samples (docs/site/constraints.md). The links are the particle's own topologies: the
// solver only corrects positions. CpuConstraintRope: 24 particles joined by a Chain (◆ Rope links), the first pinned
// (InvMass 0), swinging down under gravity. CpuConstraintCloth: a 14 x 10 sheet hung from its pinned top row, linked by
// Custom Topologies (◆ Cloth links: next in the row merged with the one below; ◆ Cloth bend: two away), blown by wind.
public static partial class ParticleSamples
{
    private const int RopeParticles = 24, ClothWidth = 14, ClothRows = 10;
    private const double RopeSpacing = .12, ClothSpacing = .12;
    public const string RopeLinks = "Rope links", ClothLinks = "Cloth links", ClothBend = "Cloth bend";

    private static GraphSnapshot ConstraintSample(bool rope)
    {
        var count = rope ? RopeParticles : ClothWidth * ClothRows;
        var root = new Builder();
        var spawn = ConstraintSpawn(rope);
        var update = ConstraintUpdate(rope);
        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn);
        particle.AddChild("CpuParticleUpdate", "Update", update);
        var inputMat = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Procedural glow", ("assetPath", "string", ""),
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
        particle.Wire(inputMat, draw, "material", "value");
        var system = root.AddChild("CpuParticle", rope ? "Rope" : "Cloth", particle.Graph,
            ("capacity", "int", count), ("burst", "int", count), ("rate", "float", 0d));
        if (rope) root.Wire(FireMaterial(root, "Ball material", RopeBallMaterial()), system, CpuParticleSchema.PortId(inputMat), "value");
        else
        {
            var texture = root.Add("ProceduralTexture", "Glow texture");
            var material = root.Add("ProceduralMaterial", "Glow material", ("blend", "string", "additive"));
            root.Wire(texture, material, "texture0", "value");
            root.Wire(material, system, CpuParticleSchema.PortId(inputMat), "value");
        }
        root.Comment(rope
            ? "CpuConstraintRope · Topology (Chain) → Constraint Solver → CPU particles\n" +
              "24 particles are born in a horizontal line. Spawn gives the first one InvMass 0 (pinned) and the others 1; Update scales gravity by InvMass, so the pin stays put. The particle's Topology Graph joins the particles in birth order (Chain) as ◆ Rope links, which its Ribbon renderer draws. The Constraint Solver at the end of the Update chain takes ◆ Rope links as its Stretch links and keeps the distances the particles were born with, so the line swings down like a rope. Raise Compliance to make it stretchy, or set Break Stretch to 1.5 to let it snap. Preview: 60 FPS, frames 0–600.\n" +
              "24 個の粒が横一列に生まれます。Spawn で先頭の粒の InvMass を 0（固定）、ほかを 1 にし、Update は重力に InvMass を掛けるので固定点は動きません。パーティクルの Topology Graph が生まれた順に粒をつなぎ（Chain）、◆ Rope links としてリボンで描きます。Update チェーンの最後の Constraint Solver は ◆ Rope links を Stretch links に選び、生まれたときの間隔を保つので、列はロープのように振り下ろされます。Compliance を上げると伸び、Break Stretch を 1.5 にすると切れます。"
            : "CpuConstraintCloth · Topology (Custom) → Constraint Solver → CPU particles\n" +
              "140 particles are born as a 14 × 10 sheet hanging in the XY plane. Spawn pins the top row (InvMass = min(row, 1)). Update adds gravity and a gusting wind along Z, both scaled by InvMass. The particle's Topology Graph builds the links with Custom Topologies: ◆ Cloth links merges 'the next particle in the row' with 'the particle below', and ◆ Cloth bend does the same two particles away. The Constraint Solver (2 substeps × 16 iterations) takes them as Stretch and Bend links, so the sheet billows like a flag. A CPU Ribbon Renderer draws ◆ Cloth links too, as the threads. Preview: 60 FPS, frames 0–600.\n" +
              "14 × 10 の 140 粒が XY 平面に垂れた布として生まれます。Spawn で一番上の行を固定します（InvMass = min(行, 1)）。Update は重力と Z 方向の突風を加え、どちらにも InvMass を掛けます。パーティクルの Topology Graph が Custom Topology でつながりを作ります。◆ Cloth links は「行の次の粒」と「下の粒」を Merge し、◆ Cloth bend は 2 つ先どうしを同じようにつなぎます。Constraint Solver（2 サブステップ × 16 反復）はそれを Stretch と Bend のつながりに使うので、布は旗のようにはためきます。CPU Ribbon Renderer が、同じ ◆ Cloth links を布の糸として描きます。");
        if (!rope) return WithConstraintTopologies(root.Graph, system, rope);
        var strands = FireMaterial(root, "Rope material", RopeMaterial());
        return WithTrailMaterial(WithConstraintTopologies(root.Graph, system, rope), system, strands);
    }

    // Slanted strands that turn dark toward both edges, so the flat ribbon looks round.
    private static ProceduralRecipe RopeMaterial()
    {
        var steps = new PictureSteps(12);
        var strands = steps.Add(7, "Strands", [0], [22, .9f, 0]);
        var round = steps.Curve("Round", steps.Add(4, "Across", [0], [0, 1, 0]), (0, .25), (.2, .75), (.42, 1), (.75, .7), (1, .2));
        var shade = steps.Add(18, "Shaded strands", [steps.Curve("Grooves", strands, (0, .45), (.5, .8), (1, 1)), round]);
        return steps.Material(steps.Ramp("Colour of the rope", shade, [(0, .02f, .008f, .003f, 1), (.5f, .3f, .15f, .05f, 1), (1, .85f, .55f, .26f, 1)], "smooth"), "opaque");
    }

    // A round weight, lit from above left.
    private static ProceduralRecipe RopeBallMaterial()
    {
        var steps = new PictureSteps(13);
        var light = steps.Ramp("Lit from above left", steps.Add(5, "Away from the light", [0], [.36f, .34f, 1.35f]),
            [(0, 1, .75f, .6f, 1), (.12f, 1, .22f, .1f, 1), (.55f, .4f, .04f, .02f, 1), (1, .03f, .004f, .003f, 1)], "smooth");
        var disc = steps.Curve("Round edge", steps.Add(5, "Away from the middle", [0], [.5f, .5f, 2]), (0, 1), (.94, 1), (.98, 0), (1, 0));
        return steps.Material(steps.Add(29, "Ball", [light, steps.Add(18, "Only where the particle has alpha", [disc, steps.Add(28, "Alpha of the particle", [steps.Add(37, "Particle colour", [])], [3])])]), "masked") with { Cutoff = .5f };
    }

    // Spawn: the spawn index (ID - 1) places the particle in a line or a sheet, moved by the emitter, and pins
    // the first particle (rope) or the top row (cloth).
    private static GraphSnapshot ConstraintSpawn(bool rope)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var input = spawn.Add("CpuParticleAttributesInput", "Particle ID");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        var index = spawn.Add("Subtract", "Spawn index (ID − 1)", ("b", "float", 1d));
        spawn.Wire(input, index, "a", "id");
        var place = spawn.Add("ComposeVector4", "Place", ("r", "float", 0d), ("g", "float", 0d), ("b", "float", 0d));
        Guid pin;
        if (rope)
        {
            var x = spawn.Add("Multiply", "Along the rope", ("b", "float", RopeSpacing));
            spawn.Wire(index, x, "a");
            spawn.Wire(x, place, "r");
            pin = spawn.Add("Min", "Pin the first (InvMass)", ("b", "float", 1d));
            spawn.Wire(index, pin, "a");
        }
        else
        {
            var column = spawn.Add("Modulo", "Column", ("b", "float", (double)ClothWidth));
            spawn.Wire(index, column, "a");
            var rowStart = spawn.Add("Subtract", "Index − column");
            spawn.Wire(index, rowStart, "a");
            spawn.Wire(column, rowStart, "b", "value");
            var row = spawn.Add("Divide", "Row", ("b", "float", (double)ClothWidth));
            spawn.Wire(rowStart, row, "a");
            var x = spawn.Add("Multiply", "Across", ("b", "float", ClothSpacing));
            spawn.Wire(column, x, "a", "value");
            var centred = spawn.Add("Subtract", "Centred", ("b", "float", (ClothWidth - 1) * ClothSpacing / 2));
            spawn.Wire(x, centred, "a");
            spawn.Wire(centred, place, "r");
            var y = spawn.Add("Multiply", "Down", ("b", "float", -ClothSpacing));
            spawn.Wire(row, y, "a");
            spawn.Wire(y, place, "g");
            pin = spawn.Add("Min", "Pin the top row (InvMass)", ("b", "float", 1d));
            spawn.Wire(row, pin, "a");
        }
        var point = spawn.Add("Vector4ToVector3", "Place (XYZ)");
        spawn.Wire(place, point, "a", "value");
        var emitter = spawn.Add("CpuParticleEmitterInput", "Emitter input");
        var moved = spawn.Add("TransformPoint", "Move with the emitter");
        spawn.Wire(point, moved, "point");
        spawn.Wire(emitter, moved, "matrix", "matrix");
        spawn.Wire(moved, output, "position", "value");
        spawn.Wire(pin, output, "invMass", "value");
        var life = spawn.Add("Float", "Particle lifetime", ("value", "float", 600d));
        spawn.Wire(life, output, "life");
        Guid? shown = null;
        if (rope)
        {
            // Only the last particle shows a sprite, the weight.
            var last = spawn.Add("Smoothstep", "1 for the last particle", ("b", "float", RopeParticles - 1.8), ("c", "float", RopeParticles - 1.2));
            spawn.Wire(index, last, "a");
            var weight = spawn.Add("Lerp", "Width of the rope, size of the ball", ("a", "float", .085), ("b", "float", .3));
            spawn.Wire(last, weight, "c", "value");
            var both = spawn.Add("ScalarToVector2", "Width and height");
            spawn.Wire(weight, both, "a", "value");
            spawn.Wire(both, output, "size");
            shown = last;
        }
        else spawn.Wire(spawn.Add("FloatX2", "Glow diameter", ("value", "vector2", new[] { .05, .05 })), output, "size");
        if (shown is { } ball)
        {
            var white = spawn.Add("ComposeVector4", "White, alpha 1 for the ball", ("r", "float", 1d), ("g", "float", 1d), ("b", "float", 1d));
            spawn.Wire(ball, white, "a", "value");
            var alone = spawn.Add("Vector4ToColor", "Colour");
            spawn.Wire(white, alone, "a", "value");
            spawn.Wire(alone, output, "color");
        }
        else spawn.Wire(spawn.Add("Color", "Tint", ("value", "color", new[] { .35, .75, 1, 1 })), output, "color");
        return spawn.Graph;
    }

    // Update: gravity (and the cloth's wind) scaled by InvMass, integrated.
    private static GraphSnapshot ConstraintUpdate(bool rope)
    {
        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var force = update.Add("ComposeVector4", rope ? "Gravity" : "Gravity + wind", ("r", "float", 0d), ("g", "float", -9.81),
            ("b", "float", 0d));
        if (!rope)
        {
            // A gust along Z that travels across the sheet: 3.5 + 2.5 sin(2 age + 1.5 x).
            var lanes = update.Add("BreakVector3", "Position lanes");
            update.Wire(input, lanes, "a", "position");
            var across = update.Add("Multiply", "Phase across", ("b", "float", 1.5));
            update.Wire(lanes, across, "a", "x");
            var time = update.Add("Multiply", "Phase in time", ("b", "float", 2d));
            update.Wire(input, time, "a", "age");
            var phase = update.Add("Add", "Phase");
            update.Wire(across, phase, "a");
            update.Wire(time, phase, "b");
            var wave = update.Add("Sin", "Gust wave");
            update.Wire(phase, wave, "a");
            var gust = update.Add("Multiply", "Gust strength", ("b", "float", 2.5));
            update.Wire(wave, gust, "a", "value");
            var wind = update.Add("Add", "Wind", ("b", "float", 3.5));
            update.Wire(gust, wind, "a");
            update.Wire(wind, force, "b");
        }
        var forceVector = update.Add("Vector4ToVector3", "Force (XYZ)");
        update.Wire(force, forceVector, "a", "value");
        var mass = update.Add("ScalarToVector3", "InvMass");
        update.Wire(input, mass, "a", "invMass");
        var acceleration = update.Add("MultiplyVector3", "Pinned particles feel no force");
        update.Wire(forceVector, acceleration, "a");
        update.Wire(mass, acceleration, "b");
        var motion = update.Add("CpuParticleIntegrateMotion", "Velocity + force");
        update.Wire(input, motion, "position", "position");
        update.Wire(input, motion, "velocity", "velocity");
        update.Wire(input, motion, "delta", "stepDelta");
        update.Wire(acceleration, motion, "acceleration");
        var output = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, output, "signal", "then");
        update.Wire(motion, output, "position", "position");
        update.Wire(motion, output, "velocity", "velocity");
        return update.Graph;
    }

    // The particle's Constraint graph: one solver, no shapes.
    private static GraphSnapshot ConstraintCards(bool rope)
    {
        var cards = new Builder();
        if (rope)
            cards.Add("CpuParticleConstraintSolver", "Rope solver", ("stretchTopology", "string", RopeLinks),
                ("iterations", "int", 16), ("substeps", "int", 2), ("damping", "float", .005));
        else
            cards.Add("CpuParticleConstraintSolver", "Cloth solver", ("stretchTopology", "string", ClothLinks),
                ("bendTopology", "string", ClothBend), ("iterations", "int", 16), ("substeps", "int", 2),
                ("bendCompliance", "float", .0005), ("damping", "float", .02));
        return cards.Graph;
    }

    /// <summary>#193: gives a particle a Constraint card with this graph, at the end of its Connect.</summary>
    private static GraphNodeSnapshot WithConstraintCards(GraphNodeSnapshot particle, GraphSnapshot cards)
    {
        var owner = ParticleConnect.Add(particle, GraphLayers.ParticleConstraintKind, out var container);
        return ParticleConnect.WithGraph(owner, container.Id, cards);
    }

    /// <summary>#469: a GPU particle that runs <paramref name="program"/>, with its Constraints as cards of the Connect, each below the
    /// Topology card <paramref name="topologies"/> has for it (none: it links with a card above).</summary>
    public static GraphNodeSnapshot WithGpuConstraints(GraphNodeSnapshot particle, LiberaFx.Converter.Gpu.GpuProgram program,
        IReadOnlyList<IReadOnlyList<(string Name, int Reach)>> topologies, double maxSegment, int width)
    {
        var state = GpuParticleEditorService.ReadState(particle);
        particle = GpuParticleEditorService.WithState(particle, state with { Program = program with { Constraints = null } });
        foreach (var (settings, index) in (program.Constraints ?? []).Select((item, index) => (item, index)))
        {
            if (topologies[index].Count > 0)
            {
                particle = ParticleConnect.Add(particle, GraphLayers.ParticleTopologyKind, out var card);
                particle = ParticleConnect.WithGraph(particle, card.Id, LinkTopologyGraph(card, topologies[index], maxSegment, width));
            }
            var cards = new Builder();
            var shapes = settings.Shapes.Select(shape => cards.Add(ParticleConnect.ShapeKind, shape.Shape, ("shape", "string", shape.Shape), ("normal", "vector3", shape.Normal),
                ("offset", "float", shape.Offset), ("center", "vector3", shape.Center), ("radius", "float", shape.Radius), ("halfSize", "vector3", shape.HalfSize),
                ("inside", "bool", shape.Inside))).ToList();
            shapes.Add(cards.Add(ParticleConnect.SolverKind, "Constraint Solver", ("stretchTopology", "string", settings.StretchTopology), ("bendTopology", "string", settings.BendTopology),
                ("iterations", "int", settings.Iterations), ("substeps", "int", settings.Substeps), ("compliance", "float", settings.Compliance),
                ("bendCompliance", "float", settings.BendCompliance), ("damping", "float", settings.Damping), ("breakStretch", "float", settings.BreakStretch),
                ("collideRadius", "float", settings.CollideRadius), ("collideFriction", "float", settings.CollideFriction)));
            for (var shape = 1; shape < shapes.Count; shape++) cards.Wire(shapes[shape - 1], shapes[shape], "shapes");
            particle = WithConstraintCards(particle, cards.Graph);
        }
        return particle;
    }

    // The particle's Topology Graph: the rope's Chain (also drawn by a Ribbon renderer), or the cloth's Custom Topologies.
    private static GraphSnapshot WithConstraintTopologies(GraphSnapshot graph, Guid particleId, bool rope)
    {
        var particle = WithConstraintCards(graph.Nodes.Single(node => node.Id == particleId), ConstraintCards(rope));
        var withTopology = WithLinkTopologies(particle, rope ? [(RopeLinks, 0)] : [(ClothLinks, 1), (ClothBend, 2)], 0, ClothWidth);
        var child = withTopology.ChildGraph!;
        var nodes = child.Nodes.ToList();
        // The rope is as wide as its particles say; the threads of the cloth are thin lines along its links.
        var flow = new Builder();
        flow.Add(RibbonRendererSchema.CpuKindName, "CPU Ribbon Renderer", (TopologyLayer.DrawParameter, "string", rope ? RopeLinks : ClothLinks),
            ("width", "float", rope ? 1d : .045));
        nodes.Add(flow.Graph.Nodes.Single() with { X = 720, Y = 600 });
        var updated = withTopology with { ChildGraph = Builder.WithRendererInputs(child with { Nodes = nodes }) };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == particleId ? updated : node).ToArray() };
    }

    /// <summary>
    /// #193: gives a CPU or GPU particle node a Topology Graph with link topologies: reach 0 = a Chain (segments longer
    /// than <paramref name="maxSegment"/> break it; 0 never), reach 1 or 2 = Custom Topologies joining the particle
    /// <c>reach</c> along a row of <paramref name="width"/> and <c>reach</c> rows down (spawn index order), merged.
    /// </summary>
    public static GraphNodeSnapshot WithLinkTopologies(GraphNodeSnapshot particle, IReadOnlyList<(string Name, int Reach)> topologies,
        double maxSegment, int width)
    {
        var withTopology = GraphLayers.EnsureParticleTopology(particle, out var container);
        return ParticleConnect.WithGraph(withTopology, container.Id, LinkTopologyGraph(container, topologies, maxSegment, width));
    }

    private static GraphSnapshot LinkTopologyGraph(GraphNodeSnapshot container, IReadOnlyList<(string Name, int Reach)> topologies, double maxSegment, int width)
    {
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var rules = new Builder();
        var roots = new List<Guid>();
        foreach (var (name, reach) in topologies)
        {
            if (reach == 0)
            {
                var chain = maxSegment > 0 ? rules.Add(TopologyLayer.ChainKind.Value, "Join in birth order", ("maxSegment", "float", maxSegment))
                    : rules.Add(TopologyLayer.ChainKind.Value, "Join in birth order");
                var output = rules.Add(TopologyLayer.OutputKind.Value, name, (TopologyLayer.OutputParameter, "string", name));
                rules.Wire(chain, output, TopologyLayer.DrawPort);
                roots.Add(chain);
            }
            else
            {
                var row = rules.AddChild(TopologyLayer.CustomKind.Value, $"{reach} along the row", ClothRule(reach, false, width));
                var column = rules.AddChild(TopologyLayer.CustomKind.Value, $"{reach} down the column", ClothRule(reach, true, width));
                var merge = rules.Add("TopologyMerge", name + " (both)");
                var output = rules.Add(TopologyLayer.OutputKind.Value, name, (TopologyLayer.OutputParameter, "string", name));
                rules.Wire(row, merge, "a");
                rules.Wire(column, merge, "b");
                rules.Wire(merge, output, TopologyLayer.DrawPort);
                roots.Add(row);
                roots.Add(column);
            }
        }
        var ruleGraph = rules.Graph;
        return new GraphSnapshot([source, .. ruleGraph.Nodes.Select(node => node with { Y = node.Y + 200 })],
            [.. roots.Select(target => new GraphConnectionSnapshot(source.Id, target, TopologyLayer.DrawPort)), .. ruleGraph.Connections]);
    }

    // A Custom Topology rule: Link To = the particle `reach` further along the row (-1 past the row's end), or `reach`
    // rows down (past the last row the index is out of range, so it links nothing).
    private static GraphSnapshot ClothRule(int reach, bool down, int width)
    {
        var rule = new Builder();
        var point = rule.Add("TopologyPoint", "This particle");
        var output = rule.Add(RenderGraphSchema.OutputKind, "Output", (RenderGraphSchema.RendererTypeParameter, "string",
            GraphNodeDefinition.Find(TopologyLayer.CustomKind)!.TypeId.ToString("D")));
        if (down)
        {
            var below = rule.Add("Add", $"Index + {reach} × width", ("b", "float", (double)(reach * width)));
            rule.Wire(point, below, "a", "index");
            rule.Wire(below, output, "linkTo");
        }
        else
        {
            // left = width − reach − column: 1 or more while the partner is in the row. Link To = min(max(left, 0), 1)
            // × (index + reach + 1) − 1, which is index + reach inside the row and −1 past its end.
            var column = rule.Add("Modulo", "Column", ("b", "float", (double)width));
            rule.Wire(point, column, "a", "index");
            var left = rule.Add("Subtract", "Room left in the row", ("a", "float", (double)(width - reach)));
            rule.Wire(column, left, "b", "value");
            var floor = rule.Add("Max", "At least 0", ("b", "float", 0d));
            rule.Wire(left, floor, "a");
            var inside = rule.Add("Min", "1 inside the row", ("b", "float", 1d));
            rule.Wire(floor, inside, "a", "value");
            var next = rule.Add("Add", $"Index + {reach + 1}", ("b", "float", (double)(reach + 1)));
            rule.Wire(point, next, "a", "index");
            var picked = rule.Add("Multiply", "Kept inside the row");
            rule.Wire(inside, picked, "a", "value");
            rule.Wire(next, picked, "b");
            var link = rule.Add("Subtract", $"Index + {reach} or −1", ("b", "float", 1d));
            rule.Wire(picked, link, "a");
            rule.Wire(link, output, "linkTo");
        }
        return rule.Graph;
    }
}
