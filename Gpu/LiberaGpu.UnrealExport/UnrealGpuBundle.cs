using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Gpu;

namespace LiberaGpu.UnrealExport;

/// <summary>
/// A standalone .lfxgpu file: one GPU program delivery, the shape of a package's programs[i].delivery, which
/// Core's gpu_payload::readGpuProgram (C ABI libera_gpu_payload_read_program) reads. Not a cooked Unreal asset or
/// an executable shader: the packets run on the shared interpreter after the engine's importer has read them
/// through Core.
/// </summary>
public sealed record UnrealGpuBundle
{
    public required string CanonicalJson { get; init; }
    public required GpuExportMetadata Metadata { get; init; }
    public required IReadOnlyList<UnrealGpuKernelPacket> RegisterKernels { get; init; }
    /// <summary>Every declared resource id → an engine object path or builtin:white.</summary>
    public required IReadOnlyDictionary<string, string> ResourceAssetPaths { get; init; }
    public int RendererBindingsVersion { get; init; } = 1;
    public IReadOnlyList<UnrealGpuRendererBinding> RendererBindings { get; init; } = [];
}

/// <summary>One register packet: Base64 of the little-endian LGPK bytes.</summary>
public sealed record UnrealGpuKernelPacket(string Id, KernelStage Stage, string Base64)
{
    /// <summary>#294: the operators the packet uses by full name, and the packs (with their table hash) they come from.</summary>
    public IReadOnlyList<GpuPacketOperator> Operators => GpuOperatorNames.Used(Base64);
    public IReadOnlyList<GpuPacketPack> OperatorPacks => GpuOperatorNames.Packs;
}
public sealed record UnrealGpuRendererBinding(
    string FlowId, string Renderer = "builtin:sprite",
    string Material = "builtin:default-sprite-alpha", float SizeScale = 1)
{
    /// <summary>The compiled Render Graph (Render-stage packet). Source exports use the default Sprite graph.</summary>
    public UnrealGpuRenderGraph? RenderGraph { get; init; }
}
public sealed record UnrealGpuRenderOutput(string Id, int Offset, int Width, string Space);
public sealed record UnrealGpuRenderGraph(string Base64, int Stride, IReadOnlyList<UnrealGpuRenderOutput> Outputs)
{
    /// <summary>#294: the operators the packet uses by full name, and the packs (with their table hash) they come from.</summary>
    public IReadOnlyList<GpuPacketOperator> Operators => GpuOperatorNames.Used(Base64);
    public IReadOnlyList<GpuPacketPack> OperatorPacks => GpuOperatorNames.Packs;
}

public static class UnrealGpuExporter
{
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        Converters = { new JsonStringEnumConverter() }
    };

    /// <summary>
    /// Compile validated IR and explicitly bind each texture to an Unreal object path or builtin:white.
    /// This operation never resolves, loads, or checks the type of the referenced Unreal assets.
    /// </summary>
    public static UnrealGpuBundle Compile(GpuProgram program, IReadOnlyDictionary<string, string> texturePaths,
        IReadOnlyList<UnrealGpuRendererBinding>? rendererBindings = null)
    {
        ArgumentNullException.ThrowIfNull(program);
        ArgumentNullException.ThrowIfNull(texturePaths);
        var compiled = GpuCompiler.Compile(program);
        var diagnostics = GpuBackendRegistry.BuiltIn.Validate(GpuBackendCapabilities.Unreal.Id, compiled);
        if (diagnostics.Count != 0)
        {
            throw new NotSupportedException(string.Join(" ", diagnostics.Select(diagnostic => diagnostic.Message)));
        }
        var resources = compiled.Resources;
        if (texturePaths.Count != resources.Count)
            throw new ArgumentException("Supply exactly one explicit binding for each declared texture.", nameof(texturePaths));

        var paths = new Dictionary<string, string>(resources.Count, StringComparer.Ordinal);
        foreach (var resource in resources)
        {
            if (!texturePaths.TryGetValue(resource.Id, out var path) || (path != "builtin:white" && !IsObjectPath(path)))
                throw new ArgumentException($"Texture '{resource.Id}' requires an absolute Unreal object path or explicit builtin:white.", nameof(texturePaths));
            paths.Add(resource.Id, path);
        }

        var kernels = compiled.RegisterKernels
            .Select(kernel => new UnrealGpuKernelPacket(kernel.KernelId, kernel.Stage, Convert.ToBase64String(kernel.SerializeLittleEndian())))
            .ToArray();
        var renderFlowIds = compiled.Flow.Where(flow => flow.Kind == FlowKind.RenderSprite)
            .Select(flow => flow.Id).ToHashSet(StringComparer.Ordinal);
        var renderers = rendererBindings?.ToArray() ??
            compiled.Flow.Where(flow => flow.Kind == FlowKind.RenderSprite)
                .Select(flow => new UnrealGpuRendererBinding(flow.Id)).ToArray();
        var defaultGraph = new UnrealGpuRenderGraph(
            Convert.ToBase64String(GpuRenderKernel.Compile(GpuRenderKernel.DefaultSprite(), program.Attributes).SerializeLittleEndian()),
            GpuRenderKernel.SpriteStride,
            GpuRenderKernel.SpriteOutputs.Select(output => new UnrealGpuRenderOutput(output.Id, output.Offset, output.Width, output.Space)).ToArray());
        renderers = renderers.Select(binding => binding is null || binding.RenderGraph is not null ? binding : binding with { RenderGraph = defaultGraph }).ToArray()!;
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var binding in renderers)
        {
            if (binding is null || !renderFlowIds.Contains(binding.FlowId) || !seen.Add(binding.FlowId) ||
                binding.Renderer != "builtin:sprite" ||
                binding.Material is not ("builtin:default-sprite-alpha" or "builtin:default-sprite-additive") ||
                !float.IsFinite(binding.SizeScale) || binding.SizeScale <= 0 || binding.SizeScale > 10000)
                throw new ArgumentException("Exactly one renderer binding per RenderSprite flow is required: " +
                    "builtin:sprite, builtin:default-sprite-alpha/additive, finite 0<sizeScale<=10000. Native UE materials are not evaluated.",
                    nameof(rendererBindings));
        }
        if (seen.Count != renderFlowIds.Count)
            throw new ArgumentException("Missing RenderSprite renderer binding.", nameof(rendererBindings));
        return new()
        {
            CanonicalJson = compiled.CanonicalJson,
            Metadata = compiled.GetExportMetadata(),
            RegisterKernels = Array.AsReadOnly(kernels),
            ResourceAssetPaths = paths.AsReadOnly(),
            RendererBindings = Array.AsReadOnly(renderers)
        };
    }

    public static string Serialize(UnrealGpuBundle bundle)
    {
        ArgumentNullException.ThrowIfNull(bundle);
        return JsonSerializer.Serialize(bundle, JsonOptions);
    }

    private static bool IsObjectPath(string? path)
    {
        if (string.IsNullOrEmpty(path) || path.Length > 1024 || path[0] != '/')
            return false;
        var dot = path.LastIndexOf('.');
        var slash = path.LastIndexOf('/');
        if (slash < 1 || dot <= slash + 1 || dot == path.Length - 1)
            return false;
        return !path.Any(c => char.IsWhiteSpace(c) || char.IsControl(c) || c == '\\' || c == ':');
    }
}
