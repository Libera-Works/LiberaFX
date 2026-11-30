param(
    [string]$RuntimeRoot = (Split-Path $PSScriptRoot -Parent),
    [switch]$Verify
)
$ErrorActionPreference = 'Stop'
$sourcePath = Join-Path $RuntimeRoot 'Shared/Shaders/Procedural/LibraProcedural.compute'
$source = [IO.File]::ReadAllText($sourcePath).Replace("`r`n", "`n")
$banner = "// AUTO-GENERATED from Runtime/Shared/Shaders/Procedural/LibraProcedural.compute - DO NOT EDIT.`n"

$functions = $source.Substring($source.IndexOf('uint phash'))
$glsl = $functions.Replace('[unroll]', '').Replace('[loop]', '')
$glsl = $glsl.Replace('[numthreads(8,8,1)]', 'layout(local_size_x=8,local_size_y=8,local_size_z=1) in;')
$glsl = $glsl.Replace('void Generate(uint3 id : SV_DispatchThreadID)', 'void main()')
$glsl = $glsl.Replace('if(any(id.xy>=_Resolution)) return;', 'uvec3 id=gl_GlobalInvocationID; if(any(greaterThanEqual(id.xy,uvec2(_Resolution)))) return;')
foreach ($type in @{float2='vec2';float3='vec3';float4='vec4';int2='ivec2';uint3='uvec3';uint4='uvec4'}.GetEnumerator()) {
    $glsl = $glsl.Replace($type.Key, $type.Value)
}
$glsl = $glsl.Replace('lerp(', 'mix(').Replace('frac(', 'fract(').Replace('fmod(', 'mod(')
$glsl = $glsl.Replace('asuint(', 'floatBitsToUint(')
$glsl = $glsl.Replace('asint(bits)', 'int(bits)').Replace('asfloat(', 'uintBitsToFloat(')
$glsl = $glsl.Replace('asint(', 'floatBitsToInt(')
$glsl = $glsl.Replace('_LocalTime.xxxx', 'vec4(_LocalTime)')
$glsl = $glsl.Replace('all(isfinite(v))', '(!any(isnan(v)) && !any(isinf(v)))')
$glsl = $glsl.Replace('clamp(v,-65504.0,65504.0)', 'clamp(v,vec4(-65504.0),vec4(65504.0))')
$glsl = $glsl.Replace('clamp(frame,0.0,cells-1.0)', 'clamp(frame,0.0,cells-1.0)')
$glsl = $glsl.Replace('max(a,1e-6)', 'max(a,vec4(1e-6))').Replace('clamp(op.p.x,-32,32)', 'clamp(op.p.x,-32.0,32.0)')
$glsl = $glsl.Replace('pow(max(a,vec4(1e-6)),clamp(op.p.x,-32.0,32.0))', 'pow(max(a,vec4(1e-6)),vec4(clamp(op.p.x,-32.0,32.0)))')
$glsl = [regex]::Replace($glsl, '(case (?:4|5|6|7|8|9|10|11|12|13|14|28): v=)(.*?);', '$1vec4($2);')
$glsl = [regex]::Replace($glsl, '(_Texture[0-3])\.SampleLevel\(sampler_linear_repeat,a.xy,0\)', 'textureLod($1,a.xy,0.0)')
$glsl = $glsl.Replace('_Output[id.xy]=EvaluatePixel((vec2(id.xy)+.5)/_Resolution,particle);', 'imageStore(_Output,ivec2(id.xy),EvaluatePixel((vec2(id.xy)+.5)/float(_Resolution),particle));')
$spatialBody = $glsl.Substring(0, $glsl.IndexOf('layout(local_size_x'))
$spatialCustom = @'
uniform sampler2D particle_extra_values : filter_nearest,repeat_disable;
uniform int particle_extra_count=0;
uniform int particle_extra_width=1;
float ParticleExtraRaw(float index, uint lane) {
    if(lane>=uint(particle_extra_count)) return 0.0;
    uint scalar=uint(index)*uint(particle_extra_count)+lane;
    uint texel=scalar/4u;
    return texelFetch(particle_extra_values,ivec2(int(texel%uint(particle_extra_width)),int(texel/uint(particle_extra_width))),0)[scalar%4u];
}
#ifndef LIBRA_PARTICLE_CUSTOM_READ
#define LIBRA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<16u?ParticleMaterialBuiltinCustom(particle,channel):ParticleCustomDecode(ParticleExtraRaw(particle.index,(channel)-16u),kind))
#endif
'@
$spatialBody = $spatialBody.Replace('#ifndef LIBRA_PARTICLE_CUSTOM_READ', "$spatialCustom`n#ifndef LIBRA_PARTICLE_CUSTOM_READ")
$spatialBody = [regex]::Replace($spatialBody, '_Operations\[([ij])\]', 'ReadPixelOperation(int($1))')
$spatialHeader = @'
struct PixelOperation { uint kind; uint inputA; uint inputB; uint seed; vec4 p; vec4 q; vec4 r; };
uniform sampler2D pixel_program : filter_nearest, repeat_disable;
uniform int pixel_count=0;
uniform int pixel_output=0;
uniform float pixel_time=0.0;
uniform float pixel_emission=1.0;
uniform sampler2D _Texture0 : filter_linear, repeat_enable;
uniform sampler2D _Texture1 : filter_linear, repeat_enable;
uniform sampler2D _Texture2 : filter_linear, repeat_enable;
uniform sampler2D _Texture3 : filter_linear, repeat_enable;
float saturate(float x) { return clamp(x,0.0,1.0); }
vec4 saturate(vec4 x) { return clamp(x,vec4(0),vec4(1)); }
PixelOperation ReadPixelOperation(int i) {
    vec4 header=texelFetch(pixel_program,ivec2(0,i),0);
    uint packed=uint(header.x);
    return PixelOperation(packed&63u,uint(header.y),uint(header.z),(packed>>6u)|(uint(header.w)<<16u),texelFetch(pixel_program,ivec2(1,i),0),texelFetch(pixel_program,ivec2(2,i),0),texelFetch(pixel_program,ivec2(3,i),0));
}
'@
$spatialBody = $spatialBody.Replace('_OperationCount', 'uint(pixel_count)').Replace('_OutputRegister', 'uint(pixel_output)').Replace('_LocalTime', 'pixel_time')
$spatialBody = [regex]::Replace($spatialBody, '(>>|<<)\s*(\d+)\b(?!u)', '${1}${2}u')
$spatialBody = [regex]::Replace($spatialBody, 'case (\d+):', 'case ${1}u:')
$spatialBody = $spatialBody.Replace('clamp(sv,-65504.0,65504.0)', 'clamp(sv,vec4(-65504.0),vec4(65504.0))')
$spatialBody = $spatialBody.Replace('p, q, r;', 'p; vec4 q; vec4 r;').Replace('standard, color, custom0, custom1, custom2, custom3;', 'standard; vec4 color; vec4 custom0; vec4 custom1; vec4 custom2; vec4 custom3;')
$godotSpatialContent = "${banner}#pragma once`nnamespace liberafx::godot_adapter::procedural_shader {`ninline constexpr auto material = R`"PFXSPATIAL(`n$spatialHeader`n$spatialBody`n)PFXSPATIAL`";`n}`n"
$header = @'
#version 450
struct PixelOperation { uint kind, inputA, inputB, seed; vec4 p, q, r; };
layout(set=0,binding=0,std430) readonly buffer Operations { PixelOperation _Operations[]; };
layout(set=0,binding=1,rgba16f) uniform writeonly image2D _Output;
layout(set=0,binding=2) uniform sampler2D _Texture0;
layout(set=0,binding=3) uniform sampler2D _Texture1;
layout(set=0,binding=4) uniform sampler2D _Texture2;
layout(set=0,binding=5) uniform sampler2D _Texture3;
layout(push_constant,std430) uniform Parameters { uint count, outputRegister, resolution; float time; } pc;
#define _OperationCount pc.count
#define _OutputRegister pc.outputRegister
#define _Resolution pc.resolution
#define _LocalTime pc.time
float saturate(float x) { return clamp(x,0.0,1.0); }
vec4 saturate(vec4 x) { return clamp(x,vec4(0),vec4(1)); }
'@
$glsl = $header.Replace("`r`n", "`n") + "`n" + $glsl
$godotContent = "${banner}#pragma once`nnamespace liberafx::godot_adapter::procedural_shader {`ninline constexpr auto source = R`"PFXGLSL(`n$glsl`n)PFXGLSL`";`n}`n"

$unityContent = "${banner}$source"
$fragment = $source.Substring(0, $source.IndexOf('[numthreads(8,8,1)]')).Replace('#pragma kernel Generate', '').Replace('RWTexture2D<float4> _Output;', '')
$fragmentContent = "${banner}#ifndef LIBRA_PIXEL_PROGRAM_INCLUDED`n#define LIBRA_PIXEL_PROGRAM_INCLUDED`n${fragment}`n#endif`n"
$unrealFragment = $functions.Substring(0, $functions.IndexOf('[numthreads(8,8,1)]'))
$unrealCustom = @'
float ParticleMaterialCustom(ParticleMaterialValues particle, uint channel, uint kind, PixelProgramContext context, Texture2D extraTexture) {
#if LIBRA_GPU_PARTICLE_CUSTOM
    if(channel<3u) return particle.custom0[channel];
    channel-=3u;
    if(channel>=PixelCustomStride) return 0.0;
    uint raw=PixelCustomData[uint(particle.index)*PixelCustomStride+channel];
    return ParticleCustomDecodeBits(raw,kind);
#else
    if(channel<16u) return ParticleMaterialBuiltinCustom(particle,channel);
    channel-=16u;
    if(channel>=context.extraCount || context.extraWidth==0u) return 0.0;
    uint scalar=uint(particle.index)*context.extraCount+channel;
    uint texel=scalar/4u;
    float raw=extraTexture.Load(int3(texel%context.extraWidth,texel/context.extraWidth,0))[scalar%4u];
    return ParticleCustomDecode(raw,kind);
#endif
}
'@
$unrealFragment = [regex]::Replace($unrealFragment, '(?s)#ifndef LIBRA_PARTICLE_CUSTOM_READ.*?#endif', $unrealCustom)
$unrealFragment = $unrealFragment.Replace('LIBRA_PARTICLE_CUSTOM_READ(particle,channel-8u,kind)', 'ParticleMaterialCustom(particle,channel-8u,kind,context,extraTexture)')
$unrealFragment = $unrealFragment.Replace('uint channel, uint kind)', 'uint channel, uint kind, PixelProgramContext context, Texture2D extraTexture)')
$unrealFragment = $unrealFragment.Replace('ParticleMaterialLane(particle,uint(op.q[component]),uint(op.r[component]))', 'ParticleMaterialLane(particle,uint(op.q[component]),uint(op.r[component]),context,extraTexture)')
$unrealFragment = $unrealFragment.Replace('ParticleMaterialValues particle)', 'ParticleMaterialValues particle, PixelProgramContext context, Texture2D program, Texture2D texture0, Texture2D texture1, Texture2D texture2, Texture2D texture3, Texture2D extraTexture, SamplerState linearSampler)')
$unrealFragment = $unrealFragment.Replace(',particle)', ',particle,context,program,texture0,texture1,texture2,texture3,extraTexture,linearSampler)')
$unrealFragment = [regex]::Replace($unrealFragment, '_Operations\[([ij])\]', 'ReadPixelOperation(program,$1)')
$unrealFragment = $unrealFragment.Replace('_LocalTime', 'context.time').Replace('_OperationCount', 'context.count').Replace('_OutputRegister', 'context.outputRegister')
foreach ($slot in 0..3) { $unrealFragment = $unrealFragment.Replace("_Texture$slot", "texture$slot") }
$unrealFragment = $unrealFragment.Replace('sampler_linear_repeat', 'linearSampler')
$unrealFragmentHeader = @'
struct PixelOperation { uint kind, inputA, inputB, seed; float4 p, q, r; };
struct PixelProgramContext {
    uint count, outputRegister;
    float time;
    uint extraCount, extraWidth;
};
#if LIBRA_GPU_PARTICLE_CUSTOM
StructuredBuffer<uint> PixelCustomData;
uint PixelCustomStride;
#endif
PixelOperation ReadPixelOperation(Texture2D program, uint index) {
    float4 h=program.Load(int3(0,index,0)); uint packed=uint(h.x);
    PixelOperation op;
    op.kind=packed&63u;op.inputA=uint(h.y);op.inputB=uint(h.z);op.seed=(packed>>6)|(uint(h.w)<<16);
    op.p=program.Load(int3(1,index,0));op.q=program.Load(int3(2,index,0));op.r=program.Load(int3(3,index,0));
    return op;
}
'@
$unrealCompatibility = @'
float4 EvaluatePixel(float2 uv,ParticleMaterialValues particle,PixelProgramContext context,Texture2D program,Texture2D texture0,Texture2D texture1,Texture2D texture2,Texture2D texture3,SamplerState linearSampler) {
    context.extraCount=0u;context.extraWidth=0u;particle.index=0.0;
    return EvaluatePixel(uv,particle,context,program,texture0,texture1,texture2,texture3,texture0,linearSampler);
}
'@
$unrealFragmentContent = "${banner}#ifndef LIBRA_PIXEL_MATERIAL_INCLUDED`n#define LIBRA_PIXEL_MATERIAL_INCLUDED`n$unrealFragmentHeader`n$unrealFragment`n$unrealCompatibility`n#endif`n"

$unrealBody = $source.Replace('#pragma kernel Generate', '#include "/Engine/Public/Platform.ush"')
# UE's stable constant-buffer parser requires parameter names to start with a letter.
$unrealBody = [regex]::Replace($unrealBody, '\b_(OperationCount|OutputRegister|Resolution|LocalTime|Operations|Output|Texture[0-3])\b', 'LibraProcedural$1')
$unrealContent = "${banner}$unrealBody"

$targets = @(
    @{ Path = (Join-Path $RuntimeRoot 'Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraPixelMaterial.ush'); Content = $unrealFragmentContent },
    @{ Path = (Join-Path $RuntimeRoot 'Integrations/Godot/src/Procedural/LibraProceduralMaterialShader.h'); Content = $godotSpatialContent },
    @{ Path = (Join-Path $RuntimeRoot 'Integrations/Unity/Runtime/Resources/LibraPixelProgram.hlsl'); Content = $fragmentContent },
    @{ Path = (Join-Path $RuntimeRoot 'Integrations/Unity/Runtime/Resources/LibraProcedural.compute'); Content = $unityContent },
    @{ Path = (Join-Path $RuntimeRoot 'Integrations/Godot/src/Procedural/LibraProceduralShaderSource.h'); Content = $godotContent },
    @{ Path = (Join-Path $RuntimeRoot 'Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraProcedural.usf'); Content = $unrealContent }
)

$utf8NoBom = [Text.UTF8Encoding]::new($false)
foreach ($target in $targets) {
    $target.Content = $target.Content.Replace("`r`n", "`n")
    if ($Verify) {
        if (!(Test-Path -LiteralPath $target.Path)) {
            throw "Generated procedural shader missing: $($target.Path)"
        }
        $actual = [IO.File]::ReadAllText($target.Path).Replace("`r`n", "`n")
        if ($actual -ne $target.Content) {
            throw "Generated procedural shader is out of date: $($target.Path). Run Runtime/tools/Generate-ProceduralShaders.ps1."
        }
    } else {
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target.Path)) | Out-Null
        [IO.File]::WriteAllText($target.Path, $target.Content, $utf8NoBom)
    }
}
