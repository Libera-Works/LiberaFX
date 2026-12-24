LIBERA_DECLARATIONS
LIBERA_KERNELS
// The procedural texture kernel: the pixel interpreter (PixelInterpreter.lsl, imported) evaluated once per texel.
void GenerateMain(uint3 id)
{
    uint2 texel=uint2(id.x,id.y+LIBERA_CONST(FirstLine));
    if(texel.x>=LIBERA_CONST(Resolution) || texel.y>=LIBERA_CONST(Resolution)) return;
    ParticleMaterialValues particle;
    particle.index=0.0;
    particle.standard=float4(0,0,0,0); particle.color=particle.standard; particle.custom0=particle.standard;
    particle.custom1=particle.standard; particle.custom2=particle.standard; particle.custom3=particle.standard;
    particle.spriteCurrent=particle.standard; particle.spriteNext=particle.standard; particle.spriteTime=particle.standard;
    // A texture bake sees no scene: depth and camera are far, so Depth Fade and Camera Fade are 1.
    particle.view=float4(65504.0,65504.0,0,0);
    particle.lodFade=float4(0,0,0,0);
    particle.normal=float3(0,0,0); particle.toward=float3(0,0,0);
    particle.axisX=float3(0,0,0); particle.axisY=float3(0,0,0); particle.axisZ=float3(0,0,0);
    particle.cameraX=float3(0,0,0); particle.cameraY=float3(0,0,0); particle.cameraZ=float3(0,0,0); particle.acrossX=float3(0,0,0); particle.acrossY=float3(0,0,0);
    LIBERA_STORE(Output,texel,EvaluatePixel((float2(texel)+.5)/float(LIBERA_CONST(Resolution)),particle LIBERA_CONTEXT_ARGS));
}
