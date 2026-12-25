using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #378: a GPU ribbon is as wide as its Size says, like a CPU ribbon. ribbon-width-*.lfxp (--topology-fixtures) each hold one
// white ribbon of Size 0.4 that rises from the origin along +Y and faces the camera (particles joined by birth). Unreal's
// Libera.Editor.GpuRibbonMaterial, Unity's LiberaGpuRibbonMaterialVerification and Godot's gpu_ribbon_material_smoke measure each
// one in a flat picture:
//   cpu             the CPU ribbon the others must equal
//   gpu-strip       nothing on Material: the built-in strip
//   gpu-engine      an Engine Material: the strips as a surface
//   gpu-procedural  a Procedural Material (particle colour)
//   slant-*         #494: the same with a Width Direction (3, 0, 4) in the ribbon's Render Graph, so 0.6 of the width is across
//                   the picture: 0.24 m (cpu, gpu-strip, and gpu-procedural for the surface)
internal static partial class MaterialParameterFixtures
{
    internal static IEnumerable<(string Name, GraphSnapshot Graph)> RibbonWidths()
    {
        foreach (var (name, material) in new[]
                 {
                     ("cpu", null), ("gpu-strip", null), ("gpu-engine", TopologyLayerTests.RibbonEngineMaterial()),
                     ("gpu-procedural", ProceduralGraph.WithRecipe(Node("ProceduralMaterial"), Pixel(37))),
                     ("slant-cpu", null), ("slant-gpu-strip", null),
                     ("slant-gpu-procedural", ProceduralGraph.WithRecipe(Node("ProceduralMaterial"), Pixel(37)))
                 })
        {
            var owner = Node("OwnerMatrix");
            var (system, pin, layer) = ParticleRibbon(!name.EndsWith("cpu", StringComparison.Ordinal), Node("TopologyChain"), 1);
            if (name.StartsWith("slant", StringComparison.Ordinal))
                system = Changed(system, RibbonRendererSchema.Is, card => Constant(card, "widthDirection",
                    Node("FloatX3", Parameter("value", "vector3", new double[] { 3, 0, 4 }))));
            var edges = new List<GraphConnectionSnapshot> { new(owner.Id, system.Id, "drawMatrix", "value") };
            if (material is not null) edges.Add(new(material.Id, system.Id, pin, "value"));
            yield return ("ribbon-width-" + name, new GraphSnapshot(material is null ? [owner, layer, system] : [owner, layer, system, material], edges)
                { AutoDestroyWhenIdle = false });
        }
    }

    /// <summary>The samples that draw GPU ribbons, which #378 made half as wide: each needed a new Width multiplier. A
    /// Direct Ribbon Renderer counts too when it draws GPU particles.</summary>
    internal static void VerifyGpuRibbonSamples()
    {
        string[] expected = ["GpuFireworks"];
        var generated = ParticleSamples.Names.Where(name => HasGpuRibbon(ParticleSamples.Create(name))).Order(StringComparer.Ordinal).ToArray();
        if (!generated.SequenceEqual(expected)) throw new InvalidOperationException("Generated samples with a GPU ribbon: " + string.Join(", ", generated));
        var files = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*" + ProjectFileService.FileExtension);
        var shipped = files.Where(file =>
        {
            using var stream = new MemoryStream(File.ReadAllBytes(file)); // in memory: a pending file read would wait for this thread for ever
            return HasGpuRibbon(ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph);
        }).Select(Path.GetFileNameWithoutExtension).Order(StringComparer.Ordinal).ToArray();
        if (!shipped.SequenceEqual(expected))
            throw new InvalidOperationException($"Of {files.Length} shipped samples these have a GPU ribbon: " + string.Join(", ", shipped));
    }

    private static bool HasGpuRibbon(GraphSnapshot graph)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        return package.Templates.Select(template => template.GpuPrograms).Append(package.RootGpuPrograms)
            .Any(programs => programs.AsSpan().IndexOf("\"topologyDraws\":[{"u8) >= 0);
    }
}
