using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The picture of a Fluid 2D on a texture pin of a Procedural Material (#488, docs/design/fluid-fields.md section 12). How it is read is
/// a part of the program, so the engines only hand over the texture.
/// </summary>
/// <param name="Output">What the author chose. <see cref="Delivered"/> is what the engine hands over.</param>
internal sealed record FluidPicture(Guid Producer, string Output, uint Width, uint Height)
{
    internal const string Dye = "DyeOutput", Color = "ColorOutput", Field = "FieldOutput";

    /// <summary>The program makes the straight colour from the dye: the rows of the engines' own colour pictures differ.</summary>
    internal string Delivered => Output == Color ? Dye : Output;

    // Values of a Texture node beside its slot. They stay in the recipe of the package, from which a renderer's copy is compiled again.
    internal const int KindAt = 1, WidthAt = 2, HeightAt = 3;
    private const float Raw = 1, Straight = 2;

    /// <summary>The pictures by the material and its pin, for the materials of these nodes.</summary>
    internal static Dictionary<(Guid Material, int Slot), FluidPicture> Of(IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes,
        ILookup<Guid, GraphConnectionSnapshot> incoming, IReadOnlyDictionary<Guid, IReadOnlyList<Guid>> scopes)
    {
        var result = new Dictionary<(Guid, int), FluidPicture>();
        foreach (var node in nodes.Values.Where(node => GpuParticleEditorService.IsFluid(node.Kind)))
        {
            var state = GpuParticleEditorService.ReadState(node);
            if (state.Fluid2D is not { } settings) continue;
            foreach (var consumer in state.GeneratedConsumers ?? [])
            {
                if (ProceduralResourceSchema.TextureSlot(consumer.ParameterId) is not { } slot || !nodes.TryGetValue(consumer.TargetNodeId, out var material) ||
                    ProceduralResourceSchema.Name(material.Kind) != "ProceduralMaterial") continue;
                if (!(scopes.GetValueOrDefault(node.Id) ?? []).SequenceEqual(scopes.GetValueOrDefault(material.Id) ?? []))
                    throw new InvalidDataException($"Procedural Material '{material.Name}' shows the fluid '{node.Name}' on its pin texture{slot}, but they are not in the same instance scope.");
                if (incoming[material.Id].Any(edge => edge.TargetPortId == consumer.ParameterId))
                    throw new InvalidDataException($"Procedural Material '{material.Name}' has a wire on its pin texture{slot}, and the fluid '{node.Name}' shows its picture there too. Remove one of them.");
                if (!result.TryAdd((material.Id, slot), new(node.Id, consumer.OutputId, settings.Width, settings.Height)))
                    throw new InvalidDataException($"Procedural Material '{material.Name}' has two fluids on its pin texture{slot}.");
            }
        }
        return result;
    }

    /// <summary>The compiled recipe in which each Texture node knows how to read the fluid on its pin.</summary>
    internal static ProceduralRecipe Mark(GraphNodeSnapshot material, ProceduralRecipe recipe, IReadOnlyDictionary<(Guid Material, int Slot), FluidPicture> fluids) => recipe with
    {
        Operations = [.. recipe.Operations.Select(op =>
        {
            if (!ProceduralResourceSchema.SamplesTexture(op.Kind) || !fluids.TryGetValue((material.Id, (int)op.Values[0]), out var fluid)) return op;
            if (op.Kind != (uint)PictureKind.TextureSample)
                throw new InvalidDataException($"Procedural Material '{material.Name}': '{(string.IsNullOrWhiteSpace(op.Name) ? "Sprite Flipbook" : op.Name.Trim())}' reads texture {op.Values[0]}, " +
                    "which is the picture of a fluid. It has no cells: read it with a Texture node.");
            var values = op.Values.ToArray();
            (values[KindAt], values[WidthAt], values[HeightAt]) = (fluid.Output == Color ? Straight : Raw, fluid.Width, fluid.Height);
            return op with { Values = values };
        })]
    };

    /// <summary>How a Texture node reads: null for another picture than that of a fluid.</summary>
    internal static (uint Width, uint Height, bool Straight)? Reading(float[] values) =>
        values[KindAt] is not (Raw or Straight) ? null : ((uint)values[WidthAt], (uint)values[HeightAt], values[KindAt] == Straight);
}
