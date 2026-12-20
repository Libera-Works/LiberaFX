using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// Constraint System on GPU particles (#108, #193 stage C, docs/design/constraints.md): the editor service edits the
// Constraints section, the package carries the solver metadata and the link topology draws, and the engine fixtures. Numeric checks of the
// solver live in Converter/Gpu.Tests (ConstraintTests, a managed twin of the GpuConstraint kernels).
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
            Constraints = new GpuConstraintSettings { StretchTopology = "Links", BendTopology = "Bend links", Shapes = [new() { Shape = "sphere" }] }
        }], requireValid: true);
        Require(edited.Program.Constraints is { StretchTopology: "Links", BendTopology: "Bend links", Shapes: [{ Shape: "sphere" }] } &&
            GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Constraints is not null, "The constraints edit sets the section.");
        try
        {
            GpuParticleEditorService.Apply(graph, node.Id, [new GpuEdit { Action = "constraints", Constraints = new GpuConstraintSettings { StretchTopology = "Links", Iterations = 99 } }],
                requireValid: true);
            throw new InvalidOperationException("Invalid constraint settings must be rejected.");
        }
        catch (GpuValidationException error) when (error.Diagnostics.Any(d => d.Code == "ConstraintIterations")) { }
        Require(GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Constraints!.Iterations == 8, "A rejected edit leaves the section unchanged.");
        Require(GpuParticleEditorService.Apply(graph, node.Id, [new GpuEdit { Action = "constraints-remove" }]).Program.Constraints is null,
            "constraints-remove clears the section.");

        VerifyCard();

        // The package delivers the solver metadata with the custom word offsets, and a link topology draw per branch of
        // the picked topologies (the cloth's Custom Topologies merge two branches each).
        foreach (var (name, program, topologies) in Samples())
        {
            var package = SpawnableGroupPackage.Compile(Graph(program, Guid.NewGuid(), topologies));
            using var payload = JsonDocument.Parse(package.RootGpuPrograms);
            var delivery = payload.RootElement.GetProperty("programs")[0].GetProperty("delivery");
            var metadata = delivery.GetProperty("metadata");
            var constraints = metadata.GetProperty("constraints");
            var stride = metadata.GetProperty("customFloatStride").GetInt32();
            Require(constraints.GetProperty("iterations").GetInt32() == program.Constraints!.Iterations &&
                constraints.GetProperty("restOffset").GetInt32() + 8 <= stride && constraints.GetProperty("prevOffset").GetInt32() + 3 <= stride &&
                constraints.GetProperty("linkOffset").GetInt32() + 8 <= stride,
                $"The {name} package carries the constraint metadata inside the custom stride.");
            var draws = delivery.GetProperty("topologyDraws").EnumerateArray().ToArray();
            var stretch = draws.Count(draw => draw.TryGetProperty("links", out var links) && links.GetInt32() == 1);
            var bend = draws.Count(draw => draw.TryGetProperty("links", out var links) && links.GetInt32() == 2);
            var expected = topologies.Any(topology => topology.Reach != 0) ? (2, program.Constraints.BendTopology.Length > 0 ? 2 : 0) : (1, 0);
            Require((stretch, bend) == expected && draws.All(draw => draw.GetProperty("publishOnly").GetBoolean()),
                $"The {name} package builds its link topologies as publish-only link draws ({stretch} Stretch, {bend} Bend).");
        }
        RejectsWrongTopologies();
        Console.WriteLine("GPU constraint checks passed.");
    }

    // The Flow shows the Constraints card: Add declares InvMass and the section, the fields edit it, Remove clears it.
    private static void VerifyCard()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = GpuParticleEditorService.Create(graph);
        var window = new Window { Width = 1200, Height = 900 };
        var view = new GpuWorkspaceView();
        var inspector = view.FindControl<ScrollViewer>("GpuInspectorHost")!;
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("*,420") };
        layout.Children.Add(view);
        Grid.SetColumn(inspector, 1);
        layout.Children.Add(inspector);
        window.Content = layout;
        window.Show();
        try
        {
            view.Open(graph, node.Id);
            Dispatcher.UIThread.RunJobs();
            Button Find(string name) => view.GetLogicalDescendants().Concat(inspector.GetLogicalDescendants())
                .OfType<Button>().FirstOrDefault(b => b.Name == name)
                ?? throw new InvalidOperationException($"The Constraints card shows {name}.");
            Find("ConstraintsAddButton").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            var state = GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
            Require(state.Program.Constraints is not null && state.Program.Attributes.Any(a => a.Id == GpuConstraints.InvMassAttribute),
                "Add Constraints sets the section and declares InvMass.");
            Require(view.GetLogicalDescendants().OfType<TextBlock>().Any(t => t.Name == "ConstraintsCost") &&
                inspector.GetLogicalDescendants().OfType<TextBox>().Any(t => t.Name == "ConstraintsIterations"), "The card shows the cost and the inspector shows the settings.");
            var iterations = inspector.GetLogicalDescendants().OfType<TextBox>().First(t => t.Name == "ConstraintsIterations");
            iterations.Text = "12";
            iterations.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Enter });
            Dispatcher.UIThread.RunJobs();
            Require(GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Constraints!.Iterations == 12, "The Iterations field edits the section.");
            Find("ConstraintsRemoveButton").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Constraints is null, "Remove Constraints clears the section.");
        }
        finally
        {
            view.CloseWorkspace();
            window.Close();
        }
    }

    // A picked name that is not a topology, a topology of another particle, or a Trail is rejected with a message.
    private static void RejectsWrongTopologies()
    {
        void Rejects(GpuProgram program, IReadOnlyList<(string Name, int Reach)> topologies, string expected)
        {
            try
            {
                SpawnableGroupPackage.Compile(Graph(program, Guid.NewGuid(), topologies));
            }
            catch (Exception error) when (error.Message.Contains(expected, StringComparison.Ordinal))
            {
                return;
            }
            throw new InvalidOperationException($"A GPU Constraint Solver with wrong links must be rejected ({expected}).");
        }
        var rope = GpuConstraintSamples.CreateRope();
        Rejects(rope, [("Other", 0)], "there is no topology ◆ Links");
        Rejects(rope with { Constraints = rope.Constraints! with { BendTopology = "Missing" } }, Chain, "there is no topology ◆ Missing");
    }

    private static readonly (string Name, int Reach)[] Chain = [(GpuConstraintSamples.Links, 0)];

    // The fixtures' Topology Graphs: a Chain that breaks past ChainBreak (rope, break, rules), or the cloth's Custom
    // Topologies (Links: 1 along the row and down; Bend links: 2).
    private static IEnumerable<(string Name, GpuProgram Program, (string Name, int Reach)[] Topologies)> Samples() =>
    [
        ("gpu-constraint-rope", GpuConstraintSamples.CreateRope(), Chain),
        ("gpu-constraint-cloth", GpuConstraintSamples.CreateCloth(), [(GpuConstraintSamples.Links, 1), (GpuConstraintSamples.BendLinks, 2)]),
        ("gpu-constraint-break", GpuConstraintSamples.CreateBreak(), Chain),
        ("gpu-constraint-rules", GpuConstraintSamples.CreateRules(), Chain),
        ("gpu-constraint-ball", GpuConstraintSamples.CreateBall(), Chain)
    ];

    /// <summary>
    /// Engine fixtures: <c>gpu-constraint-rope</c> (4 strands of 8, first of each pinned, gravity; a Chain broken
    /// between strands), <c>-cloth</c> (8 x 8 Custom Topology grid with bend, top row pinned), <c>-break</c> (4 pairs:
    /// linked from step 2, the pushed end breaks free in step 3), <c>-ball</c> (a rope over a Sphere shape) and <c>-rules</c> (a rope with 4 substeps and a lone
    /// particle without links whose Update velocity the solver must not touch), each
    /// with <c>.node.txt</c> (the GPU Particle node id). Libera.Runtime.GpuConstraints (UE),
    /// gpu_constraint_smoke.gd (Godot) and LiberaGpuConstraintVerification (Unity) step them at 1/60 s and read back.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new fixture directory.");
        Directory.CreateDirectory(directory);
        foreach (var (name, program, topologies) in Samples())
        {
            var id = Guid.NewGuid();
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Graph(program, id, topologies))));
            File.WriteAllText(Path.Combine(directory, name + ".node.txt"), id.ToString("D"));
        }
        Console.WriteLine("GPU constraint fixtures written to " + directory);
    }

    private static GraphNodeSnapshot Node(GpuProgram program, Guid id, IReadOnlyList<(string Name, int Reach)> topologies)
    {
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = program with { Resources = state.Program.Resources, Flow = state.Program.Flow }
        };
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var burst = program.InitialBurst ?? 0;
        var width = (int)Math.Round(Math.Sqrt(program.Capacity));
        return ParticleSamples.WithLinkTopologies(RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuConstraints", 0, 0,
            definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, burst)], []))), topologies, GpuConstraintSamples.ChainBreak, width);
    }

    private static GraphSnapshot Graph(GpuProgram program, Guid id, IReadOnlyList<(string Name, int Reach)> topologies) =>
        new([Node(program, id, topologies)], []) { AutoDestroyWhenIdle = false };
}
