using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// A tagged Fluid 2D / 3D as a Fluid Field source (docs/design/field-kinds.md §7.1): while a Collect
/// Libera Fluids Field takes its tags, the engine reduces the simulation to a coarse grid (FieldGrid
/// kernel: each coarse cell the mean of Factor fine cells along each axis, velocity and density) and
/// reads it back asynchronously. Mirrors liberafx::gpu::fluidFieldFactor (LbFluidField.h).
/// </summary>
public sealed record GpuFluidField(IReadOnlyList<string> Tags, int Factor, IReadOnlyList<int> Dims)
{
    public const int MaxAxisCells = 64, MaxCells = 32768, CellBytes = 16;
    /// <summary>Async readback arrives this many frames after the reduction (a ring of three).</summary>
    public const int MinimumLatencyFrames = 2, MaximumLatencyFrames = 3;

    [JsonIgnore] public int CellCount => Dims[0] * Dims[1] * Dims[2];
    /// <summary>Bytes read back each frame while a Field collects the fluid.</summary>
    [JsonIgnore] public int TransferBytes => CellCount * CellBytes;

    public static int FactorFor(uint width, uint height, uint depth)
    {
        for (var f = 1u; f < 1024u; f++)
        {
            var (x, y, z) = ((width + f - 1) / f, (height + f - 1) / f, (depth + f - 1) / f);
            if (x <= MaxAxisCells && y <= MaxAxisCells && z <= MaxAxisCells && x * y * z <= MaxCells) return (int)f;
        }
        return 1024;
    }

    public static GpuFluidField? For(IReadOnlyList<string> tags, Fluid3DSettings settings) =>
        tags.Count == 0 ? null : Make(tags, settings.Width, settings.Height, settings.Depth);

    public static GpuFluidField? For(IReadOnlyList<string> tags, Fluid2DSettings settings) =>
        tags.Count == 0 ? null : Make(tags, settings.Width, settings.Height, 1);

    /// <summary>Bytes a Fluid 2D / 3D node's grid reads back each frame while collected (0 for other nodes).</summary>
    public static int TransferBytesOf(GraphNodeSnapshot node)
    {
        try
        {
            var state = GpuParticleEditorService.ReadState(node);
            return node.Kind.Value switch
            {
                "Fluid3D" when state.Fluid3D is { } volume => Make(["_"], volume.Width, volume.Height, volume.Depth).TransferBytes,
                "Fluid2D" when state.Fluid2D is { } fluid => Make(["_"], fluid.Width, fluid.Height, 1).TransferBytes,
                _ => 0
            };
        }
        catch (Exception error) when (error is ArgumentException or InvalidDataException or System.Text.Json.JsonException) { return 0; }
    }

    private static GpuFluidField Make(IReadOnlyList<string> tags, uint width, uint height, uint depth)
    {
        var f = FactorFor(width, height, depth);
        return new GpuFluidField(tags, f, [(int)((width + f - 1) / f), (int)((height + f - 1) / f), (int)((depth + f - 1) / f)]);
    }
}
