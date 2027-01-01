using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using static LiberaFx.Services.Gpu.GpuParticleEditorService;

namespace LiberaFx.Services.Gpu;

/// <summary>One change of a fluid: <see cref="Action"/> names it, and the other members are what that change needs.</summary>
public sealed record FluidEdit
{
    public string Action { get; init; } = "";
    /// <summary>resource-plan: the plan as JSON.</summary>
    public string? Text { get; init; }
    /// <summary>fluid-settings.</summary>
    public Fluid2DSettings? Fluid2D { get; init; }
    /// <summary>fluid3d-settings.</summary>
    public Fluid3DSettings? Fluid3D { get; init; }
    /// <summary>fluid-renderer.</summary>
    public string? Material { get; init; }
    public double? SizeScale { get; init; }
    /// <summary>fluid-output and fluid-renderer: whether the fluid draws its own plane; null = by itself.</summary>
    public bool? AutomaticPlane { get; init; }
    /// <summary>fluid-force-add and fluid-force-update.</summary>
    public Fluid2DForceNode? FluidForce { get; init; }
    /// <summary>fluid-force-remove: the id of the node.</summary>
    public string? NodeId { get; init; }
    /// <summary>fluid-consumer-bind and fluid-consumer-remove.</summary>
    public GpuGeneratedTextureConsumer? GeneratedConsumer { get; init; }
}

/// <summary>Changes a Fluid 2D or Fluid 3D node: for its screen and for the MCP tool gpu_apply_plan. A Particle on the GPU is edited in its graphs.</summary>
public static class FluidEditing
{
    /// <summary>The actions, as gpu_describe lists them.</summary>
    public static readonly IReadOnlyList<string> Actions = ["fluid-settings", "fluid-renderer", "fluid-output", "fluid-force-add", "fluid-force-update", "fluid-force-remove",
        "fluid-consumer-bind", "fluid-consumer-remove", "fluid3d-settings", "resource-plan", "resource-plan-reset"];

    /// <summary>All edits as one Undo step, or none of them.</summary>
    public static GpuEditorState Apply(GraphWorkspaceViewModel graph, Guid fluid, IReadOnlyList<FluidEdit> edits, bool requireValid = false)
    {
        var node = graph.GetNode(fluid);
        if (!IsFluid(node.Definition.Kind)) throw new ArgumentException($"'{node.Name}' is not a fluid.");
        if (edits.Count > 4096 || edits.Any(edit => edit is null)) throw new ArgumentException("A plan has at most 4096 edits, and none of them is null.");
        var state = edits.Aggregate(GpuParticleEditorService.ReadState(node), Changed);
        var value = JsonSerializer.SerializeToElement(state, Json);
        if (!IsStateValue(value)) throw new ArgumentException("The fluid exceeds the authoring limits.");
        if (requireValid && Diagnostics(state) is { Count: > 0 } errors) throw new GpuValidationException(errors);
        graph.SetParameter(node, ParameterId, value);
        return state;
    }

    private static GpuEditorState Changed(GpuEditorState state, FluidEdit edit)
    {
        switch (edit.Action)
        {
            case "resource-plan": return state with { ResourcePlanDraft = GpuResourcePlanCompiler.Parse(edit.Text ?? throw new ArgumentException("Resource plan JSON required.")) };
            case "resource-plan-reset": return state with { ResourcePlanDraft = null };
        }
        if (!Actions.Contains(edit.Action)) throw new ArgumentException($"Unknown fluid action '{edit.Action}'.");
        if (state.Fluid2D is not { } fluid)
        {
            if (edit.Action != "fluid3d-settings") throw new ArgumentException("A Fluid 3D node is edited with fluid3d-settings; it draws its own volume and has no texture outputs.");
            var volume = edit.Fluid3D ?? throw new ArgumentException("3D fluid settings are required.");
            Fluid3DCompiler.Validate(volume);
            return state with { Fluid3D = volume };
        }
        var renderer = state.FluidRenderer ?? new(Fluid2DPresets.RendererMaterial(fluid.Model));
        switch (edit.Action)
        {
            case "fluid-settings":
                var settings = edit.Fluid2D ?? throw new ArgumentException("Fluid settings are required.");
                return state with { Fluid2D = settings, FluidRenderer = new(Fluid2DPresets.RendererMaterial(settings.Model), renderer.SizeScale) };
            case "fluid-force-add" or "fluid-force-update" or "fluid-force-remove":
                var forces = Forces(fluid.Forces?.ToList() ?? [], edit);
                Fluid2DForceCompiler.Validate(forces);
                return state with { Fluid2D = fluid with { Forces = forces.Count == 0 ? null : forces } };
            case "fluid-output": return state with { FluidAutomaticPlane = edit.AutomaticPlane };
            case "fluid-consumer-bind" or "fluid-consumer-remove":
                var consumer = edit.GeneratedConsumer ?? throw new ArgumentException("Generated texture consumer required.");
                var consumers = (state.GeneratedConsumers ?? []).Where(item => item.TargetNodeId != consumer.TargetNodeId || item.ParameterId != consumer.ParameterId).ToList();
                if (edit.Action == "fluid-consumer-bind") consumers.Add(consumer);
                return state with { GeneratedConsumers = consumers.Count == 0 ? null : consumers };
            case "fluid-renderer":
                return state with { FluidRenderer = new(edit.Material ?? renderer.Material, edit.SizeScale ?? renderer.SizeScale), FluidAutomaticPlane = edit.AutomaticPlane ?? state.FluidAutomaticPlane };
            default: throw new ArgumentException("A Fluid 2D node is edited with fluid-settings.");
        }
    }

    private static List<Fluid2DForceNode> Forces(List<Fluid2DForceNode> forces, FluidEdit edit)
    {
        if (edit.Action == "fluid-force-remove")
        {
            var removed = Guid.Parse(edit.NodeId ?? throw new ArgumentException("The id of a cell-force node is required."));
            return [.. forces.Where(node => node.Id != removed).Select(node => node with { InputA = node.InputA == removed ? null : node.InputA, InputB = node.InputB == removed ? null : node.InputB })];
        }
        var force = edit.FluidForce ?? throw new ArgumentException("Cell-force node required.");
        if (edit.Action == "fluid-force-add") return [.. forces, force.Id == Guid.Empty ? force with { Id = Guid.NewGuid() } : force];
        var index = forces.FindIndex(node => node.Id == force.Id);
        if (index < 0) throw new ArgumentException("Cell-force node not found.");
        forces[index] = force;
        return forces;
    }
}
