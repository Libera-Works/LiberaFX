using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #455: the setting Depth of a Fluid 2D, for projects that were saved before it. A fluid that other effects collect was as thick
/// as one coarse cell, so it keeps that; every other one is read at any distance from its plane, as before.
/// </summary>
internal static class FluidFieldDepth
{
    public static GraphNodeSnapshot Migrate(GraphNodeSnapshot node)
    {
        if (node.Kind.Value != "Fluid2D" || node.Parameters?.Any(p => p.Id == GpuParticleEditorService.ParameterId) != true) return node;
        var state = GpuParticleEditorService.ReadState(node);
        if (state.Fluid2D is not { FieldDepth: null } fluid) return node;
        var collected = node.Parameters.Any(p => p.Id == WorldFieldTable.WriteParameter && p.Value.ValueKind == System.Text.Json.JsonValueKind.True);
        var cell = (fluid.DomainWidth / fluid.Width + fluid.DomainHeight / fluid.Height) / 2 * GpuFluidField.FactorFor(fluid.Width, fluid.Height, 1);
        return GpuParticleEditorService.WithState(node, state with { Fluid2D = fluid with { FieldDepth = collected ? cell : 0 } });
    }
}
