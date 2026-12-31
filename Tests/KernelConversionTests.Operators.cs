using System.Text.Json;
using LiberaFx.Conversion;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>Every operator of the kernels has a node in the conversion, with the same numbers, or a line here that says why it has none.</summary>
internal static partial class KernelConversionTests
{
    // The text of the operator on the attributes of the particle; its own name comes in place of $.
    private static readonly Dictionary<GpuOp, string[]> Texts = new()
    {
        [GpuOp.Add] = ["@Color + float4(1, 2, 3, 4)", "@Age + 2"], [GpuOp.Sub] = ["@Color - 0.5"], [GpuOp.Mul] = ["@Color * @Age"], [GpuOp.Div] = ["@Color / 3"],
        [GpuOp.Clamp] = ["$(@Color, 0.2, 0.7)", "$(@Age, 0.2, 0.4)"], [GpuOp.Mod] = ["$(@Color, float4(0.3, 0.4, 0.5, 0.6))", "$(@Age, 0.2)"], [GpuOp.Pow] = ["$(@Color, @Color)", "$(@Age, 2)"],
        [GpuOp.Min] = ["$(@Color, float4(0.3, 0.4, 0.5, 0.6))", "$(@Age, 0.3)"], [GpuOp.Max] = ["$(@Color, float4(0.3, 0.4, 0.5, 0.6))", "$(@Age, 0.3)"],
        [GpuOp.Normalize] = ["$(@Color)", "$(@Position)"], [GpuOp.Length] = ["$(@Color)", "$(@Position)"],
        [GpuOp.Lerp] = ["$(@Color, float4(4, 3, 2, 1), @Age)", "$(@Color, float4(4, 3, 2, 1), @Color)"], [GpuOp.Smoothstep] = ["$(0, 1, @Age)", "$(0, 1, @Color)"],
        [GpuOp.Remap] = ["$(@Age, float2(0, 2), float2(5, 9))", "$(@Color, float2(-1, 1), float2(0, 0.5))"], [GpuOp.Dot] = ["$(@Position, @Velocity)"], [GpuOp.Cross] = ["$(@Position, @Velocity)"],
        [GpuOp.Distance] = ["$(@Position, @Velocity)", "$(@Age, 3)"], [GpuOp.GradientNoise3D] = ["$(@Position, 7u)"], [GpuOp.Fbm] = ["$(@Position, 7u, 3i, 0.5)"],
        [GpuOp.Turbulence] = ["$(@Position, 7u, 3i, 0.5)"], [GpuOp.CurlNoise] = ["$(@Position, 7u, 3i, 0.5)"], [GpuOp.Ease] = ["$(@Age, 5)", "$(@Age, 29)"], [GpuOp.EaseSpeeds] = ["$(@Age, 0.5, 2)"],
        [GpuOp.Mad] = ["$(@Color, float4(0.5, 0.4, 0.3, 0.2), float4(1, 2, 3, 4))", "$(@Age, 2, 3)"], [GpuOp.Scalability] = ["scalability(1, 2, 3, 4, 5)"], [GpuOp.Compose] = ["float3(@Age, 1, @Rotation)"],
        [GpuOp.Component] = ["@Color.z"], [GpuOp.Arrive] = ["$(@Position, @Velocity, @Age, 1.5, 4)"], [GpuOp.ArriveProgress] = ["$(@Age, 1.5, 4)"],
        [GpuOp.ArriveColor] = ["$(@Color, float4(0, 1, 0, 1), @Age, 1.5, 4)"], [GpuOp.Spring] = ["$(@Position, @Velocity, float3(1, 2, 3), 20, 0.5)"],
        [GpuOp.Select] = ["$(greaterthan(@Age, 0.4), @Color, float4(4, 3, 2, 1))"], [GpuOp.GreaterThan] = ["select($(@Age, 0.4), 1, 2)"], [GpuOp.LessThan] = ["select($(@Age, 0.4), 1, 2)"]
    };

    private const string InFiles = "the tracked files and their comparison above", Inside = "only what the compiler makes, or a word that no kernel of a file has";
    private static readonly Dictionary<GpuOp, string> NoText = new()
    {
        [GpuOp.Constant] = InFiles, [GpuOp.ReadAttribute] = InFiles, [GpuOp.ReadUniform] = InFiles, [GpuOp.Random] = InFiles, [GpuOp.Reroute] = InFiles, [GpuOp.WorldField] = InFiles,
        [GpuOp.PointSetSample] = InFiles, [GpuOp.PointSetRead] = InFiles, [GpuOp.CollideShape] = InFiles, [GpuOp.EmitEvent] = InFiles, [GpuOp.Group] = InFiles, [GpuOp.GroupOutput] = InFiles,
        [GpuOp.FCurve] = "its own check below", [GpuOp.SceneCollide] = "its own check below", [GpuOp.PointSetCount] = "its own check below",
        [GpuOp.SceneDepth] = "refused: there is no node that reads the depth", [GpuOp.ReadAttributeById] = "refused: no kernel of a file has it", [GpuOp.ReadParticleFound] = "refused: no kernel of a file has it",
        [GpuOp.DecomposeTransform] = "refused", [GpuOp.TransformPoint] = "refused", [GpuOp.TransformDirection] = "refused",
        [GpuOp.And] = "refused", [GpuOp.Or] = "refused", [GpuOp.Xor] = "refused", [GpuOp.Not] = "refused", [GpuOp.Choose] = "refused", [GpuOp.Variable] = "refused",
        [GpuOp.ReadVariable] = "refused", [GpuOp.SetVariable] = "refused",
        [GpuOp.FSin] = Inside, [GpuOp.FCos] = Inside, [GpuOp.FTan] = Inside, [GpuOp.FExp] = Inside, [GpuOp.FLog] = Inside, [GpuOp.FAtan2] = Inside, [GpuOp.FPow] = Inside, [GpuOp.RandomInteger] = Inside
    };

    private static void EveryOperator()
    {
        var problems = new List<string>();
        var count = 0;
        foreach (var (op, descriptor) in GpuOperationRegistry.Operations.OrderBy(pair => pair.Key))
        {
            if (NoText.ContainsKey(op)) continue;
            foreach (var text in Texts.GetValueOrDefault(op) ?? ["$(@Color)", "$(@Age)"])
            {
                var line = text.Replace("$", descriptor.DslName, StringComparison.Ordinal);
                try
                {
                    var kernel = GpuDsl.Compile("let value = " + line + ";", "update", KernelStage.Update);
                    var type = kernel.Nodes[^1].Type;
                    var (attribute, _) = type switch { GpuType.Float => ("Rotation", 0), GpuType.Float2 => ("Size", 0), GpuType.Float3 => ("Position", 0), _ => ("Color", 0) };
                    if (Different(Card($"@{attribute} = {line};")) is { } verdict) problems.Add($"{line}: {verdict}");
                }
                catch (Exception error) when (error is not OutOfMemoryException)
                {
                    problems.Add($"{line}: " + (error is GpuValidationException check ? string.Join("; ", check.Diagnostics.Select(item => item.Message)) : error.Message));
                }
                count++;
            }
        }
        GpuNode curve = new()
        {
            Id = "curve", Op = GpuOp.FCurve, Type = GpuType.Float, Inputs = ["age"],
            Curve = new() { Keys = [new(0, 1, 0, 2, 0), new(0.4, 3, -1, 0, 1), new(0.9, -2, 0, 0, 2), new(1.5, 4, 0, 0, 0)] }
        };
        if (Different(Card(new KernelGraph { Id = "update", Stage = KernelStage.Update, Nodes = [new() { Id = "age", Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = "Age" }, curve], Writes = [new("w", "Rotation", "curve")] })) is { } wrong)
            problems.Add("F-Curve: " + wrong);

        // What asks something outside the particle: the card that the compiler makes of the node has the same operator again.
        foreach (var (line, op) in new[] { ("@Position = collide(\"Seen:position:size 0.5\", @Position, @Velocity, float3(0.1, 0.5, 0.2));", GpuOp.SceneCollide), ("@Rotation = pointSetCount(\"Shape:points\") * 1.0;", GpuOp.PointSetCount) })
            try
            {
                var old = Card(line);
                var made = Lowered(Converted(old), old.Nodes.Single().Id);
                var before = GpuParticleEditorService.ReadState(old.Nodes.Single()).Program;
                static string Look(GpuProgram program, GpuOp op) => string.Join(" ", program.Kernels.SelectMany(kernel => kernel.Nodes).Where(node => node.Op == op)
                    .Select(node => $"{node.Resource} {node.ComponentIndex} {node.RadiusFromSize} {string.Join(' ', node.Value)}"));
                if (Look(before, op).Length == 0 || Look(before, op) != Look(made, op)) problems.Add($"{line} was '{Look(before, op)}' and is '{Look(made, op)}'");
            }
            catch (Exception error) when (error is InvalidDataException or InvalidOperationException or GpuValidationException) { problems.Add($"{line}: {error.Message}"); }
        if (problems.Count > 0) throw new InvalidOperationException($"{problems.Count} operators lose their meaning in the conversion:\n" + string.Join('\n', problems));
        Console.WriteLine($"{count} uses of operators have the same numbers as nodes.");
    }

    private static GraphSnapshot Card(string update) => Card(GpuDsl.Compile(update, "update", KernelStage.Update));

    private static GraphSnapshot Card(KernelGraph update)
    {
        var program = GpuSamples.CreateEmitter(64);
        program = program with
        {
            Kernels = [GpuDsl.Compile("@Position = float3(0.3, -0.7, 0.2) + emitterPosition; @Velocity = float3(1, 3, -2); @Lifetime = 2; @Size = float2(0.2, 0.4); @Color = float4(0.9, 0.35, 0.6, 0.15); @Rotation = 0.8;", "spawn", KernelStage.Spawn), update]
        };
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("GpuParticle"))!;
        var node = new GraphNodeSnapshot(Guid.Parse("56200000-0000-4000-8000-000000000001"), definition.Kind, "Sparks", 0, 0, definition.PortType, definition.PortCategory);
        return new([GpuParticleEditorService.WithState(node, GpuParticleEditorService.ReadState(node) with { Program = program })], []);
    }

    private static GraphSnapshot Converted(GraphSnapshot old)
    {
        var (made, result) = With(new([], [new GpuKernelsToNodesStep()]), () => EarlierForm.Steps(old)!.Value);
        return result.Notes.FirstOrDefault(note => note.Kind == ConversionNoteKind.CouldNotConvert) is { } note ? throw new InvalidOperationException(note.Text) : made;
    }

    private static string? Different(GraphSnapshot old)
    {
        var verdict = Compare(old, Converted(old), old.Nodes.Single().Id);
        return verdict.StartsWith("same", StringComparison.Ordinal) ? null : verdict;
    }
}
