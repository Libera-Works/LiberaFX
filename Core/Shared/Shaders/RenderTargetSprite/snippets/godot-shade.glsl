// Godot shade of a render-target sprite: the imported pixel interpreter (PixelInterpreter.lsl), fed like the Unreal
// shade (unreal-shade.ush): instance colour, the system channels and, for CPU particles with material links, the
// particle values texture (6 texels per particle).
vec4 LiberaRenderTargetSpriteShade(SpriteVaryings varyings)
{
    uvec4 program = pc.ProgramInfo;
    if (program.x == 0u) return varyings.color;
    ParticleMaterialValues particle;
    particle.index = float(varyings.index);
    particle.color = varyings.color;
    particle.standard = ParticleMaterialStandard(varyings.misc.x, varyings.misc.z, varyings.misc.w);
    particle.spriteCurrent = varyings.current;
    particle.spriteNext = varyings.next;
    particle.spriteTime = varyings.timing;
    // A render-target pass reads no scene depth: Depth Fade and Camera Fade are 1 (soft-particles.md).
    particle.view = vec4(65504.0, 65504.0, 0.0, 0.0);
    particle.lodFade = vec4(0.0, 0.0, 0.0, 0.0);
    particle.normal = vec3(0.0);
    particle.toward = vec3(0.0);
    particle.axisX = vec3(0.0);
    particle.axisY = vec3(0.0);
    particle.axisZ = vec3(0.0);
    particle.cameraX = vec3(0.0);
    particle.cameraY = vec3(0.0);
    particle.cameraZ = vec3(0.0);
    particle.acrossX = vec3(0.0);
    particle.acrossY = vec3(0.0);
    particle.custom0 = vec4(0.0);
    particle.custom1 = vec4(0.0);
    particle.custom2 = vec4(0.0);
    particle.custom3 = vec4(0.0);
    if ((pc.Info.w & 2u) != 0u)
    {
        ivec2 texel = ivec2(int((varyings.index % 256u) * 6u), int(varyings.index / 256u));
        particle.custom0 = texelFetch(_Values, texel + ivec2(2, 0), 0);
        particle.custom1 = texelFetch(_Values, texel + ivec2(3, 0), 0);
        particle.custom2 = texelFetch(_Values, texel + ivec2(4, 0), 0);
        particle.custom3 = texelFetch(_Values, texel + ivec2(5, 0), 0);
    }
    vec4 value = EvaluatePixel(varyings.uv, particle);
    value.rgb *= pc.Options.y;
    return value;
}
