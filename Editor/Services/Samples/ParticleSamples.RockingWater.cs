using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #484, #498: water in a closed tank that rocks, for the checks and pictures of the engines. No source: the amount must stay. "RockingWater" is a
// Fluid 2D seen from the side, 2 m long, and "RockingTank" a Fluid 3D of 32³ cells in 1 m. A force to the side swings once in 2.4 s and 1.8 s.
public static partial class ParticleSamples
{
    public const string RockingWaterName = "RockingWater", RockingTankName = "RockingTank";

    public static GraphSnapshot RockingWater(bool volume, float push = 0, int cells = 0)
    {
        var state = volume
            ? new GpuEditorState
            {
                Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Water, (uint)(cells == 0 ? 32 : cells)) with
                {
                    SourceEnabled = false,
                    Forces = [.. Swing(3.5f, 0, push == 0 ? 2.5f : push, 0).Select(card => new Fluid3DForceNode
                        { Id = card.Id, Kind = card.Kind, X = card.X, Y = card.Y, InputA = card.InputA, InputB = card.InputB })]
                }
            }
            : new GpuEditorState
            {
                Fluid2D = Fluid2DPresets.Create(Fluid2DModel.FreeSurface, (uint)(cells == 0 ? 128 : cells), (uint)(cells == 0 ? 64 : cells / 2)) with
                {
                    DomainWidth = 2, DomainHeight = 1, ExposureCompensation = 1, Forces = Swing(2.6f, 0, push == 0 ? .8f : push, 0)
                },
                FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.FreeSurface), 1)
            };
        var root = new Builder();
        root.Add(volume ? "Fluid3D" : GpuParticleEditorService.FluidKind.Value, volume ? RockingTankName : RockingWaterName,
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        return Place(root.Graph with { AutoDestroyWhenIdle = false }, volume ? RockingTankName : RockingWaterName);
    }
}
