using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Gpu;

/// <summary>#151 2b: the CPU-only attributes a CPU sprite's GPU program reads (its named attributes).</summary>
public static class CpuSpriteAttribute
{
    public const string Seed = "CpuSeed";
    public const string Id = "CpuId";
    public const string NormalizedAge = "CpuNormalizedAge";
    public const string Orientation = "CpuOrientation";
    public static string Custom(int index) => $"CpuCustom{index:D3}";
}

/// <summary>A CPU sprite's Render Graph cannot run on the GPU sprite path with CPU semantics; the reason is shown.</summary>
public sealed class CpuSpriteFallbackException(string message) : Exception(message);

/// <summary>
/// One named attribute of a CPU sprite's GPU program: the runtime writes, per particle, the value the CPU Render
/// Graph evaluator passes for that input (Source: seed, id, normalizedAge, orientation or custom; Index: the custom
/// slot) as float, at word Offset of the uploaded particle.
/// </summary>
public sealed record CpuSpriteGpuInput(string Source, int Index, int Offset, int Width);

/// <summary>
/// The Render-stage packet of a CPU sprite's Render Graph and the CPU values it reads. PositionSource says how the
/// Position output follows the particle, so the runtime measures Auto bounds from the CPU positions of the current
/// frame (docs/design/cpu-particle-speed.md, "Bounds"): "particle" (Local Position), "drawnParticle" (Position, through
/// the Draw Matrix); null when it is anything else, and BoundsFallback says why (the draw then has the scene-wide box
/// unless its bounds are Fixed). SizeSource says the Size output is the particle size times the draw's Draw scale
/// ("particle") or the constant SizeConstant ("constant"), so the runtime can bound the sprites' reach on the CPU before
/// (or without) measuring it on the GPU. A Direct Draw's size is also times the lengths of the Draw Matrix's X and Y axes: it
/// keeps its source, because the engines' estimate takes the largest axis of a "drawnParticle" placement.
/// </summary>
public sealed record CpuSpriteGpuProgram(GpuRenderProgram Program, IReadOnlyList<CpuSpriteGpuInput> Inputs,
    string? PositionSource = null, string? BoundsFallback = null, string? SizeSource = null, double[]? SizeConstant = null);

public static partial class GpuRenderGraph
{
    /// <summary>
    /// #151 2b, #285 stage 2: compiles a CPU Sprite or Model Renderer's Render Graph for the GPU chain, keeping the CPU evaluator's
    /// semantics (docs/design/cpu-particle-speed.md, "Fix 2b"): the particle words are uploaded as on GPU particles, and
    /// the CPU-only inputs (Seed, ID, Normalized Age, Orientation, Particle Custom) as custom attributes the runtime
    /// computes as the CPU evaluator does. A graph that cannot lower that way returns the reason instead; the draw then
    /// stays on the CPU path.
    /// </summary>
    public static (CpuSpriteGpuProgram? Program, string? Fallback) CompileCpuRenderer(GraphNodeSnapshot renderer)
    {
        if (renderer.ChildGraph is { } child &&
            NodeAvailability.Problems(child, NodePlace.GpuRender, [renderer.Id]).FirstOrDefault() is { } problem)
            return (null, NodeAvailability.Describe(problem));
        try
        {
            var (lowered, builder, kernel) = LowerCpuRenderer(renderer);
            // An F-Curve without the CPU VM's table means something else on the GPU. The CPU reads the noises in 64-bit numbers, so a graph that the CPU can evaluate
            // keeps them there; one that reads the camera is evaluated here in any case, and the difference is that of a GPU Particle card (#562).
            var perCamera = (ViewDependenceRules.Of(RenderGraphCompilation.Lower(renderer).Inputs, ParticleSort.Resolve(renderer)) & ViewDependenceRules.PerCamera) != 0;
            if (kernel.Nodes.FirstOrDefault(node => node.Op == GpuOp.FCurve && node.CurveTable is null ||
                    !perCamera && node.Op is (GpuOp.GradientNoise3D or GpuOp.Fbm or GpuOp.Turbulence or GpuOp.CurlNoise)) is { } differing)
                return (null, $"'{differing.Op}' differs between the CPU and GPU Render Graph.");
            var compiled = GpuRenderKernel.CompileUploaded(kernel, builder.CpuInputs.Select(input => new AttributeDeclaration(input.Key, input.Value.Type)));
            var bytes = compiled.SerializeLittleEndian();
            var inputs = builder.CpuInputs.Where(input => compiled.Record.Named.ContainsKey(input.Key)).Select(input => new CpuSpriteGpuInput(input.Value.Source, input.Value.Index,
                compiled.Record.Named[input.Key].Word, ParticleAbi.FloatComponentCount(input.Value.Type))).ToArray();
            var program = new GpuRenderProgram(Convert.ToBase64String(bytes), lowered.Stride,
                lowered.Outputs.Select(output => new GpuRenderOutput(output.Id, output.Offset, output.Width, output.Space.ToString())).ToArray()) { Results = compiled.HeadOfResults };
            var (positionSource, boundsFallback) = PositionSource(lowered, kernel);
            var (sizeSource, sizeConstant) = SizeSource(lowered, kernel, positionSource == "drawnParticle");
            return (new CpuSpriteGpuProgram(program, inputs, positionSource, boundsFallback,
                sizeSource, sizeConstant), null);
        }
        catch (CpuSpriteFallbackException exception) { return (null, exception.Message); }
        catch (InvalidDataException exception) { return (null, exception.Message); }
        catch (GpuValidationException exception) { return (null, exception.Message); }
    }

    /// <summary>
    /// How the Position output follows the particle: its write is the particle's Position attribute (Local Position)
    /// or exactly the Draw Matrix rows times (Position, 1) (Position). Anything else (an offset, a computed point, no
    /// connection) cannot be bounded from the CPU positions.
    /// </summary>
    private static (string? Source, string? Fallback) PositionSource(RenderGraphCompilation.LoweredGraph lowered, KernelGraph kernel)
    {
        const string reason = "Auto bounds: the Render Graph's Position is not the particle position, so the draw has the scene-wide box (set Fixed bounds to cull it).";
        var slot = lowered.Outputs.FirstOrDefault(output => output.Id == "position");
        var write = slot is null ? null : kernel.Writes.FirstOrDefault(item => item.Attribute == GpuRenderKernel.OutputPrefix + slot.Offset);
        if (write is null) return (null, reason);
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        bool IsPosition(string id) => nodes.TryGetValue(id, out var node) && node.Op == GpuOp.ReadAttribute && node.Attribute == "Position";
        if (IsPosition(write.Value)) return ("particle", null);
        // Draw(Position, 1): Compose(Dot(drawRow0, p), Dot(drawRow1, p), Dot(drawRow2, p)), p = Compose(Position.x, .y, .z, 1).
        if (!nodes.TryGetValue(write.Value, out var compose) || compose.Op != GpuOp.Compose || compose.Inputs.Count != 3)
            return (null, reason);
        string? point = null;
        for (var row = 0; row < 3; ++row)
        {
            if (!nodes.TryGetValue(compose.Inputs[row], out var dot) || dot.Op != GpuOp.Dot || dot.Inputs.Count != 2 ||
                !nodes.TryGetValue(dot.Inputs[0], out var uniform) || uniform.Op != GpuOp.ReadUniform || uniform.Uniform != $"drawRow{row}" ||
                (point is not null && dot.Inputs[1] != point))
                return (null, reason);
            point = dot.Inputs[1];
        }
        if (point is null || !nodes.TryGetValue(point, out var homogeneous) || homogeneous.Op != GpuOp.Compose || homogeneous.Inputs.Count != 4 ||
            !nodes.TryGetValue(homogeneous.Inputs[3], out var one) || one.Op != GpuOp.Constant || one.Value is not [1.0])
            return (null, reason);
        for (var lane = 0; lane < 3; ++lane)
            if (!nodes.TryGetValue(homogeneous.Inputs[lane], out var component) || component.Op != GpuOp.Component ||
                component.ComponentIndex != lane || !IsPosition(component.Inputs[0]))
                return (null, reason);
        return ("drawnParticle", null);
    }

    /// <summary>
    /// "particle" when the Size output is exactly the particle's Size times the Draw scale (Render Particle Size),
    /// "constant" (with its value) when it is a constant; null otherwise. drawn: the same times the lengths of the Draw Matrix's
    /// X and Y axes counts too (a Direct Draw, DirectDrawSchema.Lower): the engines' estimate has the matrix's largest axis.
    /// </summary>
    private static (string? Source, double[]? Constant) SizeSource(RenderGraphCompilation.LoweredGraph lowered, KernelGraph kernel, bool drawn)
    {
        var slot = lowered.Outputs.FirstOrDefault(output => output.Id == "size");
        var write = slot is null ? null : kernel.Writes.FirstOrDefault(item => item.Attribute == GpuRenderKernel.OutputPrefix + slot.Offset);
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        if (write is null || !nodes.TryGetValue(write.Value, out var value)) return (null, null);
        if (drawn && value.Op == GpuOp.Mul && value.Inputs.Count == 2 && IsDrawAxisLength(nodes, value.Inputs[1], 0) && IsDrawAxisLength(nodes, value.Inputs[1], 1))
            value = nodes[value.Inputs[0]];
        if (value.Op == GpuOp.Constant && value.Value.Count == 2 && value.Value.All(double.IsFinite))
            return ("constant", [.. value.Value]);
        if (value.Op != GpuOp.Mul || value.Inputs.Count != 2 ||
            !nodes.TryGetValue(value.Inputs[0], out var size) || !nodes.TryGetValue(value.Inputs[1], out var scale))
            return (null, null);
        return size.Op == GpuOp.ReadAttribute && size.Attribute == "Size" && scale.Op == GpuOp.ReadUniform && scale.Uniform == "sizeScale"
            ? ("particle", null) : (null, null);
    }

    // Whether a value's lane is the length of the Draw Matrix's axis: Length(Dot(drawRow0, v), Dot(drawRow1, v), Dot(drawRow2, v))
    // with v the axis's unit vector and 0.
    private static bool IsDrawAxisLength(Dictionary<string, GpuNode> nodes, string id, int axis)
    {
        // The node a lane comes from, through the Compose and Component pairs the lowering puts between two nodes.
        (GpuNode Node, int Lane) From(string value, int lane)
        {
            var node = nodes[value];
            return node.Op == GpuOp.Compose && lane < node.Inputs.Count ? From(node.Inputs[lane], 0)
                : node is { Op: GpuOp.Component, ComponentIndex: { } component } ? From(node.Inputs[0], component) : (node, lane);
        }
        var length = From(id, axis).Node;
        return length.Op == GpuOp.Length && Enumerable.Range(0, 3).All(row => From(length.Inputs[0], row).Node is { Op: GpuOp.Dot } dot &&
            nodes[dot.Inputs[0]] is { Op: GpuOp.ReadUniform } uniform && uniform.Uniform == $"drawRow{row}" &&
            Enumerable.Range(0, 4).All(lane => From(dot.Inputs[1], lane) is { Node.Op: GpuOp.Constant } unit &&
                unit.Node.Value.ElementAtOrDefault(unit.Lane) == (lane == axis ? 1 : 0)));
    }

    private static (RenderGraphCompilation.LoweredGraph Lowered, GpuRenderKernelBuilder Builder, KernelGraph Kernel) LowerCpuRenderer(
        GraphNodeSnapshot renderer)
    {
        var lowered = RenderGraphCompilation.Lower(renderer, requireUsable: false);
        var builder = new GpuRenderKernelBuilder(renderer, cpuParticles: true);
        return (lowered, builder, builder.Build(lowered));
    }

    /// <summary>
    /// #394: a CPU particle is uploaded without its Seed and Alive (Layout.json, upload). A node that would read
    /// one keeps the draw on the CPU path, with its name in the reason; the runtime refuses a packet that reads one.
    /// </summary>
    internal static void RequireUploaded(string attribute, string node)
    {
        if (ParticleAbi.IsBuiltinAttribute(attribute) && GpuParticleLayout.Uploaded.All(slot => slot.ToString() != attribute))
            throw new CpuSpriteFallbackException($"'{node}' reads the GPU particle's {attribute}, which a CPU particle does not have.");
    }

    /// <summary>Tests: the CPU sprite's render kernel before register compilation (its nodes and output writes).</summary>
    internal static KernelGraph CpuSpriteKernel(GraphNodeSnapshot renderer) => LowerCpuRenderer(renderer).Kernel;
}
