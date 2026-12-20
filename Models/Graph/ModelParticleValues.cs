using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #337: what the particle nodes of a Procedural Material read on a Model Renderer. A sprite has its particle's age, lifetime,
/// random value and custom slots beside it; a model gets them as LIBERA FX's own material parameters (shared-materials.md,
/// 4.1), which reach every instance on the CPU and the GPU: ParticleTime, and the custom lanes in the three flipbook
/// parameters, which a model has no other use for. Only the values the material reads are passed. The compiler writes them
/// on the compiled copy of the Render Output; they are never in a document.
/// </summary>
public static class ModelParticleValues
{
    private const string Parameter = "modelParticleValues";
    public const string CustomPrefix = "custom:";
    /// <summary>Four lanes in each flipbook parameter: custom0 to custom2 of the pixel program.</summary>
    public const int CustomLanes = 12;
    /// <summary>A lane an unlinked parameter reads and nothing fills: it stays 0 and is not free for a link.</summary>
    private const int Zero = -2;
    private const int WholeNumber = (int)LiberaFx.Converter.Gpu.GpuType.Int, WholeNumberUnsigned = (int)LiberaFx.Converter.Gpu.GpuType.UInt;
    private static readonly string[] CustomParameters = ["FlipbookCurrent", "FlipbookNext", "FlipbookTime"];

    /// <summary>What one renderer passes: its Render Graph, and the custom slot of each lane (negative = not passed).</summary>
    public sealed record Passed(GraphNodeSnapshot Renderer, IReadOnlyList<int> Slots);

    /// <param name="gpuSources">The GPU Particle's named attributes, or null for a CPU renderer. A slot is then 0 to 2 for Custom0 to
    /// Custom2, and 3 + the word of another attribute; the Render Graph turns it into a float (GpuRenderGraph.CustomWord).</param>
    public static Passed Prepare(GraphNodeSnapshot renderer, ProceduralRecipe material, IReadOnlyList<ParticleMaterialBinding> links,
        IReadOnlyList<ParticleMaterialCustomSource>? gpuSources = null)
    {
        var gpu = gpuSources is not null;
        var time = material.Operations.Any(op => op.Kind is >= 33 and <= 36);
        var slots = Enumerable.Repeat(-1, CustomLanes).ToArray();
        var linked = new List<int>();
        foreach (var op in material.Operations.Where(op => op.Kind == 38))
        {
            if (links.SingleOrDefault(link => link.ParameterId == op.Link) is { } link)
            {
                if (gpuSources is not null)
                {
                    link = ParticleMaterialBindings.ResolveGpuSource(link, gpuSources);
                    if (gpuSources.FirstOrDefault(source => source.Attribute == link.Attribute) is { ScalarKind: WholeNumber or WholeNumberUnsigned } whole)
                        throw new InvalidDataException($"'{renderer.Name}': a GPU Model Renderer cannot pass the whole number '{whole.Label}' to its material. Use a Float attribute.");
                }
                var channels = ParticleMaterialBindings.Channels(link, op.ParameterWidth, gpu);
                time |= channels.Any(channel => channel < 4);
                linked.AddRange(channels.Where(channel => channel >= 8).Select(channel => channel - 8));
                continue;
            }
            if (op.Values[3] != 0) continue;
            for (var lane = 0; lane < op.ParameterWidth; ++lane)
            {
                var slot = (int)op.Values[0] * 4 + (int)op.Values[1] + lane;
                if (slot >= CustomLanes)
                    throw new InvalidDataException($"'{renderer.Name}': the material parameter '{op.ParameterName}' reads Custom {slot} without a link; a Model Renderer passes Custom 0 to {CustomLanes - 1}. Link it.");
                slots[slot] = !gpu || slot < 3 ? slot : Zero;
            }
        }
        // A linked slot keeps its own lane when it has one; the others take a free lane.
        var own = gpu ? 3 : CustomLanes; // a GPU slot from 3 on is a word of the particle, not a lane
        foreach (var slot in linked.Where(slot => slot < own)) slots[slot] = slot;
        foreach (var slot in linked.Where(slot => slot >= own).Distinct())
        {
            var lane = Array.IndexOf(slots, -1);
            if (lane < 0) throw new InvalidDataException($"'{renderer.Name}': a Model Renderer passes at most {CustomLanes} custom values to its material.");
            slots[lane] = slot;
        }
        if (!time && slots.All(slot => slot < 0)) return new(renderer, slots);
        renderer = RenderGraphSchema.WithDefault(renderer);
        var value = JsonSerializer.SerializeToElement((time ? "time" : "") + ";" + string.Join(',', slots));
        return new(renderer with
        {
            ChildGraph = renderer.ChildGraph! with
            {
                Nodes = renderer.ChildGraph.Nodes.Select(node => node.Kind.Value != RenderGraphSchema.OutputKind ? node
                    : node with { Parameters = [.. node.Parameters ?? [], new NodeParameterSnapshot(Parameter, "string", value)] }).ToArray()
            }
        }, slots);
    }

    internal static void AddPins(IReadOnlyList<NodeParameterSnapshot>? output, List<MaterialParameterPins.Pin> pins)
    {
        if (output?.FirstOrDefault(parameter => parameter.Id == Parameter)?.Value.GetString() is not { } text) return;
        var parts = text.Split(';');
        // The user's own ParticleTime pin holds what they wired to it, so the material shows that.
        if (parts[0] == "time" && pins.All(pin => pin.Slot.Id != MaterialParameterPins.PinId("libera.params/ParticleTime")))
            pins.Add(MaterialParameterPins.Own("ParticleTime", ["age", "normalizedAge", "life", "seed"]));
        var slots = parts[1].Split(',').Select(int.Parse).ToArray();
        for (var block = 0; block < CustomParameters.Length; ++block)
        {
            var lanes = slots.Skip(block * 4).Take(4).ToArray();
            if (lanes.Any(slot => slot >= 0))
                pins.Add(MaterialParameterPins.Own(CustomParameters[block], lanes.Select(slot => slot < 0 ? "" : CustomPrefix + slot).ToArray()));
        }
    }
}
