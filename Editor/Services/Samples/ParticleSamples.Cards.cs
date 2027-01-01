using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// Cards written as a file has them (docs/design/effect-ir.md): particles on the GPU that the editor makes by itself.
public static partial class ParticleSamples
{
    /// <summary>The graphs of a text in which a line "## path" starts the graph of that path. Each reading has ids of its own.</summary>
    internal static GraphSnapshot Cards(string text)
    {
        var file = new EffectFile { AssetId = Guid.NewGuid() };
        foreach (var part in text.ReplaceLineEndings("\n").Split("## ", StringSplitOptions.RemoveEmptyEntries))
        {
            var lines = part.TrimEnd().Split('\n');
            file.Graphs.Add(lines[0], new() { Code = [.. lines[1..]] });
        }
        var read = EffectReader.ReadToOpen(file);
        if (read.Problems.Count > 0) throw new InvalidOperationException("The text of a sample is wrong: " + read.Problems[0]);
        return read.Graph with { AssetId = null, Lines = null };
    }

    private const string MetaballDroplets = """
        ## main
        `Fusing GPU droplets` = particles(runsOn: .Gpu, capacity: 32)
        attributeGraph = attributeLayer()
        ## Fusing GPU droplets
        emission = emission()
        `GPU Metaball Renderer` = particle.metaballRenderer()
        spawn = particle.spawn()
        update = particle.update()
        ## Fusing GPU droplets/GPU Metaball Renderer
        renderView = render.view()
        matrixAxes(matrix: renderView)
        renderParticle = render.particle()
        render.output(position: renderParticle, color: renderParticle.color)
        ## Fusing GPU droplets/emission
        emissionStart = emissionStart()
        on emissionStart {
          initialBurst = burst(value: 0)
        }
        emitterRate = emitterRate(rate: 8)
        add = emitterRate + initialBurst
        output `Spawn requests` = add
        ## Fusing GPU droplets/spawn
        spawn = particle.stageEvent()
        on spawn {
          particle.write(position: emitFromShape, velocity: vector3_, color: toColor, size: vector2_, life: scalar)
        }
        vector4_ = (0.1, 0.65, 1, 1)
        toColor = vector4ToColor(vector4_)
        scalar = 4
        emitFromShape = emitFromShape(pointSet: 'Fusing GPU droplets sphere', pick: 'inside', followEmitter: true)
        vector2_ = (2, 2)
        vector3_ = (0, 0, 0)
        ## Fusing GPU droplets/update
        update = particle.stageEvent()
        on update {
          particle.write(position: add)
        }
        particleAttributes = particle.read()
        time = time()
        sin = sin(time)
        multiply = sin * 0.08
        cos = cos(time)
        multiply2 = cos * 0.08
        composeVector3 = vector3(multiply, 0.04, multiply2)
        multiply3 = composeVector3 * toVector3
        toVector3 = scalarToVector3(particleAttributes.stepDelta)
        add = particleAttributes + multiply3
        ## attributeGraph
        `Procedural Model` = model(pointSetName: 'Fusing GPU droplets sphere')
        ## attributeGraph/Procedural Model
        geometryShape = geometry.shape(shape: 'Sphere', segmentsU: 32, segmentsV: 16, size: (0.7, 0.7, 0.7), innerRadius: 0.6, sweepDegrees: 360, turns: 2, tubeRadius: 0.1, capped: true, pivotMode: 'Center', pivot: (0, 0, 0), pivotVertex: 0)
        geometry.result(geometry: geometryShape)
        """;
}
