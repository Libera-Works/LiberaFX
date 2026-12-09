using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #108 Constraint Solver samples (docs/site/constraints.md). CpuConstraintRope: 24 particles in one Chain strand,
// the first pinned (InvMass 0), swinging down under gravity. CpuConstraintCloth: a 14 x 10 Grid hung from its
// pinned top row, with Bend links, blown by a gusting wind.
public static partial class ParticleSamples
{
    private const int RopeParticles = 24, ClothWidth = 14, ClothRows = 10;
    private const double RopeSpacing = .12, ClothSpacing = .12;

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
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0), ("blendMode", "string", "Additive"));
        particle.Wire(inputMat, draw, "material", "value");
        var system = root.AddChild("CpuParticle", rope ? "Rope" : "Cloth", particle.Graph,
            ("capacity", "int", count), ("burst", "int", count), ("rate", "float", 0d));
        var texture = root.Add("ProceduralTexture", "Glow texture");
        var material = root.Add("ProceduralMaterial", "Glow material");
        root.Wire(texture, material, "texture0", "value");
        root.Wire(material, system, CpuParticleSchema.PortId(inputMat), "value");
        root.Comment(rope
            ? "CpuConstraintRope · Constraint Solver (Chain) → CPU particles\n" +
              "24 particles are born in a horizontal line. Spawn gives the first one InvMass 0 (pinned) and the others 1; Update scales gravity by InvMass, so the pin stays put. The Constraint Solver at the end of the Update chain links each particle to the one before and after it (Pattern Chain, Strand 24) and keeps the distances they were born with, so the line swings down like a rope. Raise Compliance to make it stretchy, or set Break Stretch to 1.5 to let it snap. Preview: 60 FPS, frames 0–600.\n" +
              "24 個の粒が横一列に生まれます。Spawn で先頭の粒の InvMass を 0（固定）、ほかを 1 にし、Update は重力に InvMass を掛けるので固定点は動きません。Update チェーンの最後の Constraint Solver が前後の粒をつなぎ（Pattern Chain、Strand 24）、生まれたときの間隔を保つので、列はロープのように振り下ろされます。Compliance を上げると伸び、Break Stretch を 1.5 にすると切れます。"
            : "CpuConstraintCloth · Constraint Solver (Grid) → CPU particles\n" +
              "140 particles are born as a 14 × 10 sheet hanging in the XY plane. Spawn pins the top row (InvMass = min(row, 1)). Update adds gravity and a gusting wind along Z, both scaled by InvMass. The Constraint Solver (Pattern Grid, Width 14, Bend on, 2 substeps × 16 iterations) links each particle to its row neighbours and to the particles above and below, so the sheet billows like a flag. Preview: 60 FPS, frames 0–600.\n" +
              "14 × 10 の 140 粒が XY 平面に垂れた布として生まれます。Spawn で一番上の行を固定します（InvMass = min(行, 1)）。Update は重力と Z 方向の突風を加え、どちらにも InvMass を掛けます。Constraint Solver（Pattern Grid、Width 14、Bend オン、2 サブステップ × 16 反復）が行の隣どうしと上下の粒をつなぐので、布は旗のようにはためきます。");
        return root.Graph;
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
        var size = spawn.Add("FloatX2", "Glow diameter", ("value", "vector2", new[] { .07, .07 }));
        spawn.Wire(size, output, "size");
        var color = spawn.Add("Color", "Tint", ("value", "color", rope ? new[] { 1, .7, .3, 1 } : new[] { .35, .75, 1, 1 }));
        spawn.Wire(color, output, "color");
        return spawn.Graph;
    }

    // Update: gravity (and the cloth's wind) scaled by InvMass, integrated, then the Constraint Solver.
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
        var solver = rope
            ? update.Add("CpuParticleConstraintSolver", "Rope links", ("pattern", "enum:f5e70d1d-fedf-42c5-80f0-e9b9a9d68fa4", 0),
                ("strand", "int", RopeParticles), ("iterations", "int", 16), ("substeps", "int", 2), ("damping", "float", .005))
            : update.Add("CpuParticleConstraintSolver", "Cloth links", ("pattern", "enum:f5e70d1d-fedf-42c5-80f0-e9b9a9d68fa4", 1),
                ("width", "int", ClothWidth), ("bend", "bool", true), ("iterations", "int", 16), ("substeps", "int", 2),
                ("bendCompliance", "float", .0005), ("damping", "float", .02));
        update.Wire(output, solver, "signal", "then");
        return update.Graph;
    }
}
