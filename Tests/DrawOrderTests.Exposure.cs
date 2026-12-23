using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

// #284 engine fixtures for light that does not depend on the exposure, written by --draw-order-fixtures.
public static partial class DrawOrderTests
{
    /// <summary>
    /// exposure-follows.lfxp and exposure-free.lfxp: one 1 m Direct Draw sprite at the owner in the colour (0.2, 0.1, 0.05), whose
    /// Procedural Material ends in Exposure Compensation 0 and 1. Engine tests look at both from two views with different
    /// exposures: the first follows the exposure, the second has the same colour in both.
    /// </summary>
    private static void WriteExposureFixtures(string directory)
    {
        foreach (var (file, strength) in new[] { ("exposure-follows.lfxp", 0f), ("exposure-free.lfxp", 1f) })
        {
            ProceduralPixelOperation Pixel(uint kind, uint input, params float[] values)
            {
                var operation = ProceduralResourceSchema.CreatePixel(kind, input) with { Values = new float[12] };
                values.CopyTo(operation.Values, 0);
                return operation;
            }
            var recipe = ProceduralResourceSchema.Default("ProceduralMaterial") with
            {
                Operations = [Pixel(1, 0, .2f, .1f, .05f, 1), Pixel(ProceduralResourceSchema.ExposureCompensationKind, 1, strength)],
                OutputRegister = 2
            };
            var owner = MakeFadeNode("OwnerMatrix");
            var plain = Node(DirectDrawSchema.Kind, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind)) with { Name = "Light" };
            var draw = plain with
            {
                ChildGraph = plain.ChildGraph! with
                {
                    Nodes = plain.ChildGraph.Nodes.Select(node =>
                        DrawOrder.IsRenderer(node.Kind) ? LimitedRenderer(node, 1, 1) with { Parameters = node.Parameters } : node).ToArray()
                }
            };
            var pixels = ProceduralPixelGraph.WithRecipe(MakeFadeNode("ProceduralMaterial"), recipe);
            var graph = new GraphSnapshot([owner, pixels, draw],
                [new(owner.Id, draw.Id, "drawMatrix", "value"), new(pixels.Id, draw.Id, MaterialPin(draw, DrawOrder.IsRenderer), "value")])
            { AutoDestroyWhenIdle = false };
            File.WriteAllBytes(Path.Combine(directory, file),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
        }
    }
}
