using LiberaGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Gpu;

/// <summary>#151 2b: the CPU-only attributes a CPU sprite's GPU program reads (custom attributes after the built-ins).</summary>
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
/// One CustomData word range of a CPU sprite's GPU program: the runtime writes, per particle, the value the CPU Render
/// Graph evaluator passes for that input (Source: seed, id, normalizedAge, orientation or custom; Index: the custom
/// slot) as float, at Offset words into the particle's CustomStride words.
/// </summary>
public sealed record CpuSpriteGpuInput(string Source, int Index, int Offset, int Width);

/// <summary>The Render-stage packet of a CPU sprite's Render Graph and the CPU values it reads.</summary>
public sealed record CpuSpriteGpuProgram(GpuRenderProgram Program, IReadOnlyList<CpuSpriteGpuInput> Inputs, int CustomStride);

public static partial class GpuRenderGraph
{
    /// <summary>
    /// #151 2b: compiles a CPU Sprite Renderer's Render Graph for the GPU sprite path, keeping the CPU evaluator's
    /// semantics (docs/design/cpu-particle-speed.md, "Fix 2b"): the particle words are uploaded as on GPU particles, and
    /// the CPU-only inputs (Seed, ID, Normalized Age, Orientation, Particle Custom) as custom attributes the runtime
    /// computes as the CPU evaluator does. A graph that cannot lower that way returns the reason instead; the draw then
    /// stays on the CPU path.
    /// </summary>
    public static (CpuSpriteGpuProgram? Program, string? Fallback) CompileCpuSprite(GraphNodeSnapshot renderer)
    {
        // F-Curves are CPU-only in GPU particle graphs (the GPU F-Curve is a sampled table); here they are unrolled exactly.
        if (renderer.ChildGraph is { } child &&
            NodeAvailability.Problems(child, NodePlace.GpuRender, [renderer.Id])
                .FirstOrDefault(item => GraphNodeDefinition.Find(item.Node.Kind)?.TypeName != "FloatFCurve") is { } problem)
            return (null, NodeAvailability.Describe(problem));
        try
        {
            var (lowered, builder, kernel) = LowerCpuSprite(renderer);
            // Ops whose GPU meaning differs from the CPU VM's (a sampled curve, the GPU random stream).
            if (kernel.Nodes.FirstOrDefault(node => node.Op is GpuOp.FCurve or GpuOp.Random) is { } differing)
                return (null, $"'{differing.Op}' differs between the CPU and GPU Render Graph.");
            var attributes = ParticleAbi.Attributes
                .Concat(builder.CpuInputs.Select(input => new AttributeDeclaration(input.Key, input.Value.Type))).ToArray();
            var compiled = GpuRenderKernel.Compile(kernel, attributes);
            var layout = ParticleAbi.ComputeExtendedLayout(attributes);
            var inputs = builder.CpuInputs.Select(input => new CpuSpriteGpuInput(input.Value.Source, input.Value.Index,
                layout.Offsets[input.Key].FloatOffset, ParticleAbi.FloatComponentCount(input.Value.Type))).ToArray();
            var program = new GpuRenderProgram(Convert.ToBase64String(compiled.SerializeLittleEndian()), lowered.Stride,
                lowered.Outputs.Select(output => new GpuRenderOutput(output.Id, output.Offset, output.Width, output.Space.ToString())).ToArray());
            return (new CpuSpriteGpuProgram(program, inputs, layout.FloatStride), null);
        }
        catch (CpuSpriteFallbackException exception) { return (null, exception.Message); }
        catch (InvalidDataException exception) { return (null, exception.Message); }
        catch (GpuValidationException exception) { return (null, exception.Message); }
    }

    private static (RenderGraphCompilation.LoweredGraph Lowered, GpuRenderKernelBuilder Builder, KernelGraph Kernel) LowerCpuSprite(
        GraphNodeSnapshot renderer)
    {
        var lowered = RenderGraphCompilation.Lower(renderer, requireUsable: false);
        var builder = new GpuRenderKernelBuilder(renderer, cpuParticles: true);
        return (lowered, builder, builder.Build(lowered));
    }

    /// <summary>Tests: the CPU sprite's render kernel before register compilation (its nodes and output writes).</summary>
    internal static KernelGraph CpuSpriteKernel(GraphNodeSnapshot renderer) => LowerCpuSprite(renderer).Kernel;
}
