using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>#225 stage 3b: Render Particle Custom of GPU particles reads an attribute by name.</summary>
internal static class RenderParticleCustomTests
{
    private static readonly AttributeDeclaration[] Named =
        [new("Glow", GpuType.Float), new("Heat", GpuType.Float3), new("Hot", GpuType.Bool), new("Count", GpuType.Int), new("Spare", GpuType.Float2)];

    internal static void Run()
    {
        // The pin has the attribute's type, and the program reads the attribute.
        foreach (var (name, type, port) in new[] { ("Glow", GpuType.Float, "Float"), ("Heat", GpuType.Float3, "FloatX3"), ("Hot", GpuType.Bool, "Float"), ("Custom1", GpuType.Float, "Float") })
        {
            var read = Read(name, type);
            Require(Port(read) == port, $"{name}: the Value pin is {port}");
            var without = GpuRenderGraph.Compile(Renderer(null), State()).Base64;
            Require(GpuRenderGraph.Compile(Renderer(read), State()).Base64 != without, $"{name}: the Render Graph reads it");
        }
        // Nothing writes Spare: it is not stored and reads 0.
        GpuRenderGraph.Compile(Renderer(Read("Spare", GpuType.Float2)), State());
        Refused(Read("Gone", GpuType.Float), "does not have (it has: Custom0, Custom1, Custom2, Glow, Heat, Hot, Count, Spare)");
        Refused(Read("Count", GpuType.Int), "cannot read whole numbers");
        Refused(Read("Heat", GpuType.Float), "it is Float3");
        Refused(Node() with { Parameters = [new("slot", "int", JsonSerializer.SerializeToElement(1))] }, "Tools/Convert-ProceduralGraphs.py");
        Require(RenderParticleCustomSchema.Choices(State().Program).Select(item => item.Id).SequenceEqual(["Custom0", "Custom1", "Custom2", "Glow", "Heat", "Hot", "Spare"]),
            "the list has the named attributes without whole numbers");

        Require(ParticleMaterialBindings.GpuAttribute(new("Custom0", GpuType.Float)) == "GpuCustom:15dbd6463a43efe33b8e449f7ac2fa63",
            "Tools/Convert-ProceduralGraphs.py writes this key (Test-ConvertProceduralGraphs.py has the same number)");

        // The editor: the list, the pin's type, the wire that no longer fits, a rename, and Undo.
        var gpu = Gpu();
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(new GraphSnapshot([gpu], []));
        var renderer = gpu.ChildGraph!.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind));
        workspace.EnterScopeGraph([gpu.Id, renderer.Id]);
        Require(workspace.IsGpuRenderGraph, "the Render Graph opens");
        var custom = workspace.Nodes.Single(node => RenderParticleCustomSchema.Is(node.BaseDefinition.Kind));
        var editor = custom.InlineParameters.Single();
        Require(editor.Id == "attribute" && editor.StringChoices.Select(choice => choice.Name).Contains("Heat (Float3)"), "a GPU node shows the list of names and no slot");
        workspace.SelectNode(custom);
        using (var inspector = new LiberaFx.ViewModels.Panels.NodePropertiesPaneViewModel(new LiberaFx.ViewModels.Graph.ActiveGraphProvider(workspace)))
            Require(inspector.Parameters.Select(parameter => parameter.Id).SequenceEqual(["attribute"]), "the Inspector shows the name alone too");
        editor.StringChoice = "Heat";
        Require(custom.Definition.PortType == "FloatX3" && RenderParticleCustomSchema.TypeOf(custom.Parameters) == GpuType.Float3, "choosing Heat makes the pin a Float3");
        Require(workspace.Connections.All(edge => edge.Source != custom), "the Float wire does not fit and goes");
        workspace.History.Undo();
        custom = workspace.Nodes.Single(node => node.Id == custom.Id); // Undo makes the nodes new
        Require(custom.Definition.PortType == "Float" && workspace.Connections.Any(edge => edge.Source == custom), "Undo brings the wire back");
        workspace.History.Redo();
        workspace.EnterScopeGraph([]);
        using (var program = new LiberaFx.ViewModels.Panels.GpuWorkspaceViewModel(workspace, gpu.Id))
            program.Edit(new GpuEdit { Action = "attribute-rename", NodeId = "Heat", Text = "Warmth" });
        Require(NameIn(workspace) == "Warmth", "the node follows a rename: " + NameIn(workspace));
        workspace.History.Undo();
        Require(NameIn(workspace) == "Heat", "one Undo takes the rename back in both");
        Console.WriteLine("Render Particle Custom by name passed.");
    }

    private static string NameIn(GraphWorkspaceViewModel workspace) => RenderParticleCustomSchema.Name(workspace.CreateSnapshot().Nodes.Single().ChildGraph!.Nodes
        .Single(node => GpuRenderGraph.IsRenderer(node.Kind)).ChildGraph!.Nodes.Single(node => RenderParticleCustomSchema.Is(node.Kind)).Parameters);

    internal static GpuEditorState State()
    {
        var state = new GpuEditorState();
        List<AttributeDeclaration> attributes = [.. state.Program.Attributes, .. Named.Select(item => item with { Key = Guid.NewGuid() })];
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        return state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(resource => resource.Id, _ => "builtin:white"),
            Program = state.Program with
            {
                Attributes = attributes,
                Kernels = [GpuDsl.Compile("@Lifetime = 2; @Size = float2(0.1, 0.1); @Color = float4(1, 1, 1, 1); @Glow = 2; @Heat = float3(1, 0.4, 0.1); @Hot = true; @Count = 3i;", "spawn", KernelStage.Spawn, options: options),
                    GpuDsl.Compile("@Velocity = float3(0, 1, 0);", "update", KernelStage.Update, options: options)]
            }
        };
    }

    /// <summary>A GPU Particle whose Render Graph reads Glow.</summary>
    internal static GraphNodeSnapshot Gpu()
    {
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var id = Guid.NewGuid();
        var node = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "Sparks", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(State(), GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 1)], [])));
        node = GpuRenderGraph.RendererPin(node).Node;
        return node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(item => GpuRenderGraph.IsRenderer(item.Kind)
            ? item with { ChildGraph = Renderer(Read("Glow", GpuType.Float)).ChildGraph } : item)] } };
    }

    private static GraphNodeSnapshot Node()
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == RenderGraphSchema.ParticleCustomKind);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 120, 620, definition.PortType, definition.PortCategory);
    }

    private static GraphNodeSnapshot Read(string name, GpuType type) => Node() with { Parameters = RenderParticleCustomSchema.Choose(null, name, type) };

    private static string Port(GraphNodeSnapshot node) => DynamicPinSchema.Effective(GraphNodeDefinition.Find(node.Kind)!, node.Parameters).OutputPorts!.Single().PortType!;

    // The value reaches the size: a Float directly, a vector by its X.
    private static GraphNodeSnapshot Renderer(GraphNodeSnapshot? read)
    {
        GraphNodeSnapshot Make(string type, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
            return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 480, 620, definition.PortType, definition.PortCategory, Parameters: parameters);
        }
        var renderer = RenderGraphSchema.WithDefault(Make("GpuParticleSpriteRenderer"));
        if (read is null) return renderer;
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var size = Make("ScalarToVector2");
        GraphNodeSnapshot? between = Port(read) switch { "FloatX3" => Make("BreakVector3"), "FloatX2" => Make("BreakVector2"), _ => null };
        GraphConnectionSnapshot[] wires = between is null ? [new(read.Id, size.Id, "a", "value")]
            : [new(read.Id, between.Id, "a", "value"), new(between.Id, size.Id, "a", "x")];
        return renderer with { ChildGraph = graph with
        {
            Nodes = [.. graph.Nodes, read, size, .. between is null ? Array.Empty<GraphNodeSnapshot>() : [between]],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"), .. wires, new(size.Id, output.Id, "size", null)]
        } };
    }

    private static void Refused(GraphNodeSnapshot read, string part)
    {
        try { GpuRenderGraph.Compile(Renderer(read), State()); }
        catch (InvalidDataException error)
        {
            Require(error.Message.Contains(part, StringComparison.Ordinal), $"the refusal says '{part}': {error.Message}");
            return;
        }
        throw new InvalidOperationException($"compiling must be refused ({part})");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
