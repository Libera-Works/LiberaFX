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

    private const string SmokeParticles = """
        ## main
        `Particles in the smoke` = particles(`Particle Input Material`: `Glow material`, runsOn: .Gpu, capacity: 4096)
        `Glow texture` = texture()
        `Glow material` = material(texture0: `Glow texture`)
        attributeGraph = attributeLayer()
        ## Particles in the smoke
        emission = emission()
        gpuSpriteRenderer = particle.spriteRenderer(material: `Particle Input Material`)
        `Particle Input Material` : input Material
        spawn = particle.spawn()
        update = particle.update()
        ## Particles in the smoke/emission
        emissionStart = emissionStart()
        on emissionStart {
          initialBurst = burst(value: 0)
        }
        emitterRate = emitterRate(rate: 300)
        add = emitterRate + initialBurst
        output `Spawn requests` = add
        ## Particles in the smoke/gpuSpriteRenderer
        facing = render.facing()
        rollAxes = render.rollAxes(right: facing, up: facing.up, angle: renderParticle.rotation)
        renderParticle = render.particle()
        render.output(position: renderParticle, right: rollAxes, up: rollAxes.up, size: renderParticle.size, color: renderParticle.color)
        ## Particles in the smoke/spawn
        spawn = particle.stageEvent()
        on spawn {
          particle.write(position: toTheEmitter, velocity: vector3_, color: toColor, size: vector2_, life: scalar)
        }
        vector4_ = (1, 0.75, 0.3, 0.8)
        toColor = vector4ToColor(vector4_)
        scalar = 5
        emitFromShape = emitFromShape(pointSet: 'Particles in the smoke sphere', pick: 'inside', followEmitter: false)
        add = addVector3((0.5, 0.1, 0.5), emitFromShape)
        toTheEmitter = transformPoint(matrix: emitterInput, point: add)
        emitterInput = particle.emitterInput()
        vector2_ = (0.03, 0.03)
        vector3_ = (0, 0, 0)
        ## Particles in the smoke/update
        update = particle.stageEvent()
        on update {
          particle.write(position: add, velocity: fluid3DSmoke2.velocity, color: toColor)
        }
        particleAttributes = particle.read()
        break = breakVector4(toVector4)
        toVector4 = colorToVector4(particleAttributes.color)
        fluid3DSmoke = particle.worldField(position: add, field: 'Fluid 3D smoke')
        fluid3DSmoke2 = particle.worldField(field: 'Fluid 3D smoke')
        multiply = fluid3DSmoke2.velocity * toVector3
        toVector3 = scalarToVector3(particleAttributes.stepDelta)
        add = particleAttributes + multiply
        multiply2 = fluid3DSmoke.density * 2
        clamp = clamp(multiply2, 0.2, 1)
        multiply3 = 0.8 * clamp
        clamp2 = clamp(particleAttributes.age, 0, 1)
        multiply4 = multiply3 * clamp2
        subtract = particleAttributes.life - particleAttributes.age
        clamp3 = clamp(subtract, 0, 1)
        multiply5 = multiply4 * clamp3
        composeVector4 = vector4(break, break.y, break.z, multiply5)
        toColor = vector4ToColor(composeVector4)
        ## Glow texture
        imageRadial = image.radial(centerU: 0.5, centerV: 0.5, scale: 2)
        imageInvert = image.invert(imageRadial)
        imageSaturate = image.saturate(imageInvert)
        image.result(color: imageSaturate)
        ## Glow material
        imageTextureSample = image.textureSample(textureSlot: 0)
        image.result(color: imageTextureSample)
        ## attributeGraph
        `Procedural Model` = model(pointSetName: 'Particles in the smoke sphere')
        ## attributeGraph/Procedural Model
        geometryShape = geometry.shape(shape: 'Sphere', segmentsU: 32, segmentsV: 16, size: (0.16, 0.16, 0.16), innerRadius: 0.6, sweepDegrees: 360, turns: 2, tubeRadius: 0.1, capped: true, pivotMode: 'Center', pivot: (0, 0, 0), pivotVertex: 0)
        geometry.result(geometry: geometryShape)
        """;

    private const string SmokeSeekers = """
        ## main
        `Particles seeking the smoke` = particles(`Particle Input Material`: `Glow material`, runsOn: .Gpu, capacity: 2048)
        `Glow texture` = texture()
        `Glow material` = material(texture0: `Glow texture`)
        attributeGraph = attributeLayer()
        ## Particles seeking the smoke
        emission = emission()
        gpuSpriteRenderer = particle.spriteRenderer(material: `Particle Input Material`)
        `Particle Input Material` : input Material
        spawn = particle.spawn()
        update = particle.update()
        ## Particles seeking the smoke/emission
        emissionStart = emissionStart()
        on emissionStart {
          initialBurst = burst(value: 0)
        }
        emitterRate = emitterRate(rate: 120)
        add = emitterRate + initialBurst
        output `Spawn requests` = add
        ## Particles seeking the smoke/gpuSpriteRenderer
        facing = render.facing()
        rollAxes = render.rollAxes(right: facing, up: facing.up, angle: renderParticle.rotation)
        renderParticle = render.particle()
        render.output(position: renderParticle, right: rollAxes, up: rollAxes.up, size: renderParticle.size, color: renderParticle.color)
        ## Particles seeking the smoke/spawn
        spawn = particle.stageEvent()
        on spawn {
          particle.write(position: toTheEmitter, velocity: vector3_, color: toColor, size: vector2_, life: scalar)
        }
        vector4_ = (0.4, 0.8, 1, 0.9)
        toColor = vector4ToColor(vector4_)
        scalar = 6
        emitFromShape = emitFromShape(pointSet: 'Particles seeking the smoke sphere', pick: 'inside', followEmitter: false)
        add = addVector3((0.5, 1.4, 0.5), emitFromShape)
        toTheEmitter = transformPoint(matrix: emitterInput, point: add)
        emitterInput = particle.emitterInput()
        vector2_ = (0.04, 0.04)
        vector3_ = (0, 0, 0)
        ## Particles seeking the smoke/update
        update = particle.stageEvent()
        on update {
          particle.write(position: add2, velocity: multiply4)
        }
        particleAttributes = particle.read()
        smoke = particle.worldField(field: 'Smoke')
        multiply = smoke * 3
        multiply2 = smoke.direction * toVector3
        toVector3 = scalarToVector3(multiply)
        multiply3 = multiply2 * toVector3_2
        toVector3_2 = scalarToVector3(particleAttributes.stepDelta)
        add = particleAttributes.velocity + multiply3
        multiply4 = multiplyVector3(add, (0.98, 0.98, 0.98))
        multiply5 = multiply4 * toVector3_2
        add2 = particleAttributes + multiply5
        ## Glow texture
        imageRadial = image.radial(centerU: 0.5, centerV: 0.5, scale: 2)
        imageInvert = image.invert(imageRadial)
        imageSaturate = image.saturate(imageInvert)
        image.result(color: imageSaturate)
        ## Glow material
        imageTextureSample = image.textureSample(textureSlot: 0)
        image.result(color: imageTextureSample)
        ## attributeGraph
        `Procedural Model` = model(pointSetName: 'Particles seeking the smoke sphere')
        ## attributeGraph/Procedural Model
        geometryShape = geometry.shape(shape: 'Sphere', segmentsU: 32, segmentsV: 16, size: (1.2, 1.2, 1.2), innerRadius: 0.6, sweepDegrees: 360, turns: 2, tubeRadius: 0.1, capped: true, pivotMode: 'Center', pivot: (0, 0, 0), pivotVertex: 0)
        geometry.result(geometry: geometryShape)
        """;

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
