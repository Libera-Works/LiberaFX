using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaGpu.Core;

namespace LiberaFx.Tests;

// Constraint System on GPU particles (#108 stage 1, docs/design/constraints.md): the editor service edits the
// Constraints section, the package carries the solver metadata, and the engine fixtures. Numeric checks of the
// solver live in Gpu/LiberaGpu.Core.Tests (ConstraintTests, a managed twin of the GpuConstraint kernels).
public static class GpuConstraintTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static void Run()
    {
        // The editor service sets, validates and removes the Constraints section (one undoable edit each).
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = GpuParticleEditorService.Create(graph);
        var edited = GpuParticleEditorService.Apply(graph, node.Id, [new GpuEdit
        {
            Action = "constraints",
            Constraints = new GpuConstraintSettings { Pattern = GpuConstraintPattern.Grid, Width = 8, Bend = true }
        }], requireValid: true);
        Require(edited.Program.Constraints is { Pattern: GpuConstraintPattern.Grid, Width: 8, Bend: true } &&
            GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Constraints is not null, "The constraints edit sets the section.");
        try
        {
            GpuParticleEditorService.Apply(graph, node.Id, [new GpuEdit { Action = "constraints", Constraints = new GpuConstraintSettings { Iterations = 99 } }],
                requireValid: true);
            throw new InvalidOperationException("Invalid constraint settings must be rejected.");
        }
        catch (GpuValidationException error) when (error.Diagnostics.Any(d => d.Code == "ConstraintIterations")) { }
        Require(GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Constraints!.Iterations == 8, "A rejected edit leaves the section unchanged.");
        Require(GpuParticleEditorService.Apply(graph, node.Id, [new GpuEdit { Action = "constraints-remove" }]).Program.Constraints is null,
            "constraints-remove clears the section.");

        // The package delivers the solver metadata with the custom word offsets.
        foreach (var (name, program) in Samples())
        {
            var package = SpawnableGroupPackage.Compile(Graph(program, Guid.NewGuid()));
            using var payload = JsonDocument.Parse(package.RootGpuPrograms);
            var metadata = payload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("metadata");
            var constraints = metadata.GetProperty("constraints");
            var stride = metadata.GetProperty("customFloatStride").GetInt32();
            Require(constraints.GetProperty("iterations").GetInt32() == program.Constraints!.Iterations &&
                constraints.GetProperty("restOffset").GetInt32() + 8 <= stride && constraints.GetProperty("prevOffset").GetInt32() + 3 <= stride,
                $"The {name} package carries the constraint metadata inside the custom stride.");
        }
        Console.WriteLine("GPU constraint checks passed.");
    }

    private static IEnumerable<(string Name, GpuProgram Program)> Samples() =>
    [
        ("gpu-constraint-rope", GpuConstraintSamples.CreateRope()),
        ("gpu-constraint-cloth", GpuConstraintSamples.CreateCloth()),
        ("gpu-constraint-break", GpuConstraintSamples.CreateBreak())
    ];

    /// <summary>
    /// Engine fixtures: <c>gpu-constraint-rope</c> (4 strands of 8, first of each pinned, gravity), <c>-cloth</c>
    /// (8 x 8 Grid with bend, top row pinned) and <c>-break</c> (4 pairs, the pushed end breaks free in step 2), each
    /// with <c>.node.txt</c> (the GPU Particle node id). Libera.Runtime.GpuConstraints (UE),
    /// gpu_constraint_smoke.gd (Godot) and LiberaGpuConstraintVerification (Unity) step them at 1/60 s and read back.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new fixture directory.");
        Directory.CreateDirectory(directory);
        foreach (var (name, program) in Samples())
        {
            var id = Guid.NewGuid();
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Graph(program, id))));
            File.WriteAllText(Path.Combine(directory, name + ".node.txt"), id.ToString("D"));
        }
        Console.WriteLine("GPU constraint fixtures written to " + directory);
    }

    private static GraphNodeSnapshot Node(GpuProgram program, Guid id)
    {
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = program with { Resources = state.Program.Resources, Flow = state.Program.Flow }
        };
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var burst = program.InitialBurst ?? 0;
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuConstraints", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, burst)], [])));
    }

    private static GraphSnapshot Graph(GpuProgram program, Guid id) => new([Node(program, id)], []) { AutoDestroyWhenIdle = false };
}
