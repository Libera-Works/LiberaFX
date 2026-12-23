using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

/// <summary>
/// #357: the samples FireBreath, LightningStrike, LightningStrikeToon and LightningStrikeInk. The drawn bolt is one piece from the sky to the ground with branches
/// that hang on it, its foot is never bent away from its place, and each effect ends in the way its comment says.
/// </summary>
internal static class BreathLightningSampleTests
{
    public static void Run()
    {
        foreach (var name in new[] { ParticleSamples.LightningStrikeName, ParticleSamples.LightningStrikeToonName, ParticleSamples.LightningStrikeInkName })
        {
            var graph = ParticleSamples.Create(name);
            if (name == ParticleSamples.LightningStrikeName)
            {
                Bolt(graph, name);
                Foot(graph, name);
                Glow(graph, name);
            }
            else Painted(graph, name);
            // Its sparks and smoke start after a Delay; the effect still ends with its last particle (#393).
            Require(graph.AutoDestroyWhenIdle && IdleEndHints.GoesOn(graph).Count == 0, name + " is over by itself.");
            Require(graph.Nodes.Count(node => node.Kind.Value == "CpuParticle") == (name == "LightningStrike" ? 7 : 5), name + " has its layers.");
        }
        var breath = ParticleSamples.Create(ParticleSamples.FireBreathName);
        Require(!breath.AutoDestroyWhenIdle && IdleEndHints.GoesOn(breath).Count > 0 && breath.Nodes.Count(node => node.Kind.Value == "CpuParticle") == 5, "The breath burns until Finish and has five layers.");
        // One noise for flames and smoke: it is drawn once.
        Require(breath.Nodes.Count(node => node.Name == "Flame noise") == 1 && breath.Connections.Count(edge => edge.SourceNodeId == breath.Nodes.Single(node => node.Name == "Flame noise").Id) == 2,
            "Flames and smoke of the breath read one noise.");
        Console.WriteLine("breath and lightning samples: ok");
    }

    // Every branch hangs on the trunk, the middle of this picture, or on a branch drawn before it. They go in many directions, and none runs beside the trunk.
    private static void Bolt(GraphSnapshot graph, string name)
    {
        foreach (var set in Steps(graph, "Branches").Single().Strips!.GroupBy(strip => strip.Set))
        {
            var drawn = new List<PictureLineStrip>();
            foreach (var strip in set)
            {
                var (start, end) = (strip.Points[0], strip.Points[^1]);
                Require(Math.Abs(start.X - .5f) < .002f || drawn.Any(other => other.Points.Zip(other.Points.Skip(1)).Any(piece => Away(start, piece.First, piece.Second) < .004f)),
                    $"{name}: a branch of set {set.Key} hangs in the air at {start.X}, {start.Y}.");
                Require(end.Width < .001f && strip.Points.All(point => point.X is > .1f and < .9f && point.Y is > 0 and < .95f), name + ": a branch ends thin, in the air and in the picture.");
                Require(strip.Points.Count(point => Math.Abs(point.X - .5f) < .03f && Math.Abs(point.Y - start.Y) > .05f) == 0, name + ": no branch runs beside the trunk.");
                drawn.Add(strip);
            }
            var lengths = drawn.Where(strip => Math.Abs(strip.Points[0].X - .5f) < .002f).Select(strip => MathF.Abs(strip.Points[^1].X - .5f) + MathF.Abs(strip.Points[^1].Y - strip.Points[0].Y)).Order().ToArray();
            Require(lengths.Length is >= 3 and <= 5 && lengths[^1] > 1.5f * lengths[^2], $"{name}: set {set.Key} has few branches, and one of them is the long one.");
            var rises = drawn.Count(strip => strip.Points[^1].Y < strip.Points[0].Y - .01f);
            Require(rises > 0 && rises <= drawn.Count * 3 / 5, $"{name}: branches go in many directions; {rises} of {drawn.Count} rise in set {set.Key}.");
        }
    }

    private static float Away(PictureLinePoint from, PictureLinePoint start, PictureLinePoint end)
    {
        var (x, y) = (end.X - start.X, end.Y - start.Y);
        var along = Math.Clamp(((from.X - start.X) * x + (from.Y - start.Y) * y) / Math.Max(x * x + y * y, 1e-9f), 0, 1);
        return MathF.Sqrt(MathF.Pow(from.X - start.X - along * x, 2) + MathF.Pow(from.Y - start.Y - along * y, 2));
    }

    // Core and haze of the realistic bolt are one light: it only gets darker away from the core, and its kinks are taken back with the distance.
    private static void Glow(GraphSnapshot graph, string name)
    {
        var material = Steps(graph, "Bolt material");
        var light = material.Single(step => step.Name == "Light around the bolt").Curve!.Keys;
        Require(light.Zip(light.Skip(1)).All(pair => pair.Second.Time <= .5 ? pair.Second.Value > pair.First.Value : pair.Second.Value <= pair.First.Value) && light[0].Value == 0 && light[^1].Value == 0,
            name + ": the light only falls away from the core, to nothing.");
        var back = material.Single(step => step.Name == "Sharp kinks go").Curve!.Keys;
        Require(back[0].Value == 1 && back[^1].Value == 1 && back.Where(key => Math.Abs(key.Time - .5) < .045).All(key => key.Value == 0), name + ": the core has every kink, the far light none.");
        var colours = PictureColorRamp.Read(material.Single(step => step.Name == "Colours"));
        Require(colours[0].Alpha == 0 && colours.Length >= 5 && Math.Min(colours[^1].Red, Math.Min(colours[^1].Green, colours[^1].Blue)) > 1, name + ": soft end outside, several steps, and a core above 1.");
        Console.WriteLine($"{name}: {material.Length} steps, {material.Count(step => step.Kind == 30)} picture reads");
    }

    // The painted bolt: four drawn shapes in one still picture, and a material that reads it once and keeps one shape for the whole strike.
    private static void Painted(GraphSnapshot graph, string name)
    {
        foreach (var (lines, look) in new[] { ("Bolt lines", "Bolt material"), ("Floor lines", "Floor material") })
        {
            var drawn = Steps(graph, lines).Single().Strips!;
            Require(Enumerable.Range(0, 4).All(shape => drawn.Any(strip => strip.Set == shape)), lines + " has four shapes.");
            Require(!ProceduralTexturePreview.Render(graph.Nodes.Single(node => node.Name == lines), 0, default).UsesTime && graph.Connections.All(edge => edge.TargetNodeId != graph.Nodes.Single(node => node.Name == lines).Id),
                lines + " never changes, so it is computed once for all strikes.");
            var material = Steps(graph, look);
            Vanishing(material, look == "Bolt material", look);
            Require(material[(int)material.Single(step => step.Name == "Which shape").InputA - 1].Kind == 36, look + ": the shape depends on the strike only, never on the time.");
            Require(material.Count(step => step.Kind == 30) == (look == "Bolt material" ? 3 : 1), look + " reads each picture once.");
            Console.WriteLine($"{name}: {look} {material.Length} steps, {drawn.Length} strips");
            if (material.All(step => step.Name != "Light outwards")) continue;
            var light = material.Single(step => step.Name == "Light outwards").Curve!.Keys;
            Require(light.Zip(light.Skip(1)).All(pair => pair.Second.Value >= pair.First.Value) && light[1].Value == 0, look + ": the light only falls outwards, to nothing.");
            Require(material.Single(step => step.Name == "White core").Curve!.Keys[^1].Value > 1, look + ": the core is above 1.");
        }
        // Every layer but the sparks follows one time sheet, so the whole strike blinks together. Its last row never goes dark before the end.
        var sheet = graph.Nodes.Single(node => node.Name == "Time sheet");
        Require(graph.Connections.Count(edge => edge.SourceNodeId == sheet.Id) == 4, name + ": four layers read the time sheet.");
        var rows = sheet.Curve!.Keys.GroupBy(key => (int)(key.TimeSeconds + .002)).ToArray();
        Require(rows.Length == 5 && rows.All(row => row.Last().Value == 0 && row.Max(key => key.Value) == 8), name + ": every row ends with the last pieces and then nothing.");
        Require(rows.SkipLast(1).All(row => row.SkipWhile(key => key.Value != 5).Where(key => key.Value > 0).Zip(row.SkipWhile(key => key.Value != 5).Where(key => key.Value > 0).Skip(1)).All(pair => pair.Second.Value >= pair.First.Value)), name + ": while it vanishes it never goes back to an earlier drawing.");
        Require(rows.SkipLast(1).All(row => row.Zip(row.Skip(1)).Count(pair => pair.First.Value > 0 && pair.Second.Value == 0) is >= 4 and <= 6), name + ": it goes dark some times.");
        Require(rows[4].TakeWhile(key => key.Value < 8).All(key => key.Value > 0 && key.Value != 3), name + ": the calm row stays lit and keeps its colour.");
        // Cyan and amber are single short pieces, and each shape has both.
        if (graph.Nodes.Any(node => node.Name == "Accent lines")) foreach (var pieces in Steps(graph, "Accent lines").Where(step => step.Strips is not null))
            Require(Enumerable.Range(0, 4).All(shape => pieces.Strips!.Any(strip => strip.Set == shape)), pieces.Name + ": every shape has some.");
        // Each trunk ends on the ground, at the place of the effect.
        var trunks = Steps(graph, "Bolt lines").Single().Strips!.GroupBy(strip => strip.Set).Select(shape => shape.First());
        Require(trunks.All(trunk => Math.Abs(trunk.Points[^1].X - .5f) < .002f && Math.Abs(trunk.Points[^1].Y - .97f) < .002f), name + ": every shape strikes the same place.");
    }

    // After the last full drawing no place gets wider or brighter again: its light is computed as the material does it, for every distance to the line and to a piece.
    private static void Vanishing(ProceduralPixelOperation[] material, bool bolt, string look)
    {
        const int Full = 4, Last = 8;
        var inked = material.FirstOrDefault(step => step.Name == "From outside to inside") is { } ramp ? PictureColorRamp.Read(ramp) : null;
        double At(string name, double from)
        {
            var step = material.Single(step => step.Name == name); var keys = step.Curve!.Keys;
            var next = Array.FindIndex([.. keys], key => key.Time > from);
            if (next < 0) return keys[^1].Value;
            if (next == 0) return keys[0].Value;
            var (one, other) = (keys[next - 1], keys[next]);
            return one.Interpolation == 2 ? one.Value : one.Value + (other.Value - one.Value) * (from - one.Time) / (other.Time - one.Time);
        }
        double Light(int drawing, double line, double piece)
        {
            var now = drawing / (double)(Last + 1);
            line += At("Thicker or thinner", now);
            if (bolt) line = Math.Min(line, piece + At("How much of a piece is left", now));
            if (bolt) line = Math.Min(line, line * At("How much farther", now));
            // The outlined look: its colours and its opacity by the distance.
            if (inked is not null) return Inked(.5 + line);
            return (At("Light outwards", .5 + line + At("Less light around the last ones", now)) + At("White core", .5 + line)) * At("How bright", now);
        }
        double Inked(double at)
        {
            var next = Array.FindIndex(inked!, key => key.Position > at);
            if (next <= 0) return next == 0 ? 0 : Bright(inked![^1]);
            var (one, other) = (inked![next - 1], inked[next]);
            return Bright(one) + (Bright(other) - Bright(one)) * (at - one.Position) / (other.Position - one.Position);
        }
        static double Bright(PictureColorKey key) => (key.Red + key.Green + key.Blue) * key.Alpha;
        Require(!bolt || material.Single(step => step.Name == "Inside of the line and of a piece").Kind == 20, look + ": a piece is never wider than the line.");
        for (var line = -.16; line < .035; line += .0001)
            for (var piece = bolt ? -.08 : 0; piece < (bolt ? .04 : .0001); piece += .001)
                for (var drawing = Full; drawing < Last; ++drawing)
                    Require(Light(drawing + 1, line, piece) <= Light(drawing, line, piece) + 1e-6, $"{look}: drawing {drawing + 1} is brighter than the one before, {line:0.0000} from the line and {piece:0.000} from a piece.");
    }

    private static void Foot(GraphSnapshot graph, string name) =>
        Require(Steps(graph, "Bolt path").Single(step => step.Name == "Fixed at the ground").Curve!.Keys[^1] is { Time: 1, Value: 0 }, name + ": the bolt is not bent at the ground.");

    private static ProceduralPixelOperation[] Steps(GraphSnapshot graph, string node) => ProceduralResourceSchema.ReadEffective(graph.Nodes.Single(item => item.Name == node)).Operations;

    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }
}
