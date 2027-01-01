using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;

/// <summary>
/// The graphs that tests share. Most are project files of Fixtures/Graphs, read like a sample; only what no file may hold (a GPU Particle
/// card of its own, a form of the compiler) is made in code, in the other parts of this class.
/// </summary>
internal static partial class TestGraphs
{
    public static GraphSnapshot Open(string name) => Read(Path.Combine(AppContext.BaseDirectory, "Fixtures", "Graphs", name + ProjectFileService.FileExtension));

    /// <summary>The smallest graph with a Procedural Model, Texture and Material on one Direct Draw: Slash, Shockwave or Beam.</summary>
    public static GraphSnapshot Simple(string shape) => Open("Simple" + shape);

    /// <summary>A tank that rocks with its owner, without a source of water: a flat one, or a volume.</summary>
    public static GraphSnapshot RockingWater(bool volume) => Open(volume ? "RockingTank" : "RockingWater");

    public static GraphSnapshot Read(string path)
    {
        using var file = new MemoryStream(File.ReadAllBytes(path));
        return ProjectDocumentReader.LoadAsync(file, withHistory: false).GetAwaiter().GetResult().Graph with { AssetId = null, Lines = null };
    }

    /// <summary>The project file that the editor would save for a graph.</summary>
    public static byte[] Bytes(GraphSnapshot graph) => ProjectDocumentWriter.Project(graph, null, null, out _);

    /// <summary>A graph made in code stands at its owner, with its cards arranged.</summary>
    internal static GraphSnapshot Place(GraphSnapshot graph, string name) => SnapshotLayout.ArrangeAll(OwnerWiring.Wire(graph, name));

    /// <summary>The steps of a picture or material of a sample; with a name, only up to the step of that name.</summary>
    public static ProceduralRecipe Picture(string sample, string card, string? upTo = null)
    {
        var recipe = ProceduralResourceSchema.ReadEffective(BundledSamples.Open(sample).Nodes.Single(node => node.Name == card));
        return upTo is null ? recipe : recipe with { OutputRegister = (uint)(Array.FindIndex([.. recipe.Operations], step => step.Name == upTo) is >= 0 and var at
            ? at + 1 : throw new InvalidOperationException($"{sample}: {card} has no step {upTo}.")) };
    }

    /// <summary>A particle system that gives another number of particles. A card from a file has the numbers in its Emission graph, where a
    /// parameter of the card itself would be read by nobody; a card made in code may have them as parameters.</summary>
    public static GraphNodeSnapshot Emitting(GraphNodeSnapshot particle, double? rate = null, int? burst = null, int? capacity = null)
    {
        var child = particle.ChildGraph;
        var stage = ParticleEmission.Stage(child);
        var parameters = (particle.Parameters ?? []).ToList();
        if (stage is not null)
        {
            if (!ParticleEmission.TryStaticDefaults(child, out var oldRate, out var oldBurst)) throw new InvalidOperationException(particle.Name + " has an Emission graph of its own.");
            var emission = ParticleEmission.Create(particle.Id, rate ?? oldRate, burst ?? (double)oldBurst).ChildGraph;
            child = child! with { Nodes = [.. child.Nodes.Select(node => node.Id == stage.Id ? node with { ChildGraph = emission } : node)] };
        }
        else
        {
            if (rate is { } perSecond) Set("rate", "float", perSecond);
            if (burst is { } atOnce) Set("burst", "int", atOnce);
        }
        if (capacity is { } most) Set("capacity", "int", most);
        return particle with { ChildGraph = child, Parameters = [.. parameters] };

        void Set(string id, string type, object value)
        {
            parameters.RemoveAll(parameter => parameter.Id == id);
            parameters.Add(new(id, type, JsonSerializer.SerializeToElement(value)));
        }
    }

    /// <summary>The Attribute Graph of CpuLogoMorph: both logos as Point Sets; with a texture, logo A is read from that texture of the engine.</summary>
    public static GraphSnapshot LogoShapes(string? engineTexture) =>
        (engineTexture is null ? BundledSamples.Open("CpuLogoMorph") : LogoMorph(engineTexture)).Nodes.Single(node => node.Name == "Attribute Graph").ChildGraph!;

    /// <summary>The sample CpuLogoMorph with other numbers: its logo A is read from a texture of the engine, and another number of particles is born.
    /// It stands in the world and does not follow its owner.</summary>
    public static GraphSnapshot LogoMorph(string engineTexture, double rate = 0, int burst = 3000)
    {
        var sample = Visit(BundledSamples.Open("CpuLogoMorph"));
        var owner = sample.Nodes.Single(node => node.Kind.Value == "OwnerMatrix").Id;
        return sample with { Nodes = [.. sample.Nodes.Where(node => node.Id != owner)], Connections = [.. sample.Connections.Where(wire => wire.SourceNodeId != owner)] };

        GraphSnapshot Visit(GraphSnapshot graph) => graph with { Nodes = [.. graph.Nodes.Select(node => node.Name switch
        {
            "Emission" => node with { ChildGraph = ParticleEmission.Create(node.Id, rate, burst).ChildGraph },
            "LogoA colours" => node with { ChildGraph = FromEngine(node.ChildGraph!) },
            _ => node.ChildGraph is { } child ? node with { ChildGraph = Visit(child) } : node
        })] };
        GraphSnapshot FromEngine(GraphSnapshot colours)
        {
            var logo = colours.Nodes.Single(node => node.Name == "LogoA logo").Id;
            return colours with
            {
                Nodes = [.. colours.Nodes.Where(node => node.Id != logo).Select(node => node.Kind.Value != PointAttributeCompilation.TextureKind ? node
                    : node with { Parameters = [.. (node.Parameters ?? []).Where(value => value.Id != "texture"), new("texture", "string", JsonSerializer.SerializeToElement(engineTexture))] })],
                Connections = [.. colours.Connections.Where(wire => wire.SourceNodeId != logo)]
            };
        }
    }
}
