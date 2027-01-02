using System.Text;
using System.Text.RegularExpressions;

namespace LiberaFx.Shaders.Backends;

/// <summary>HLSL as Unreal (.usf) and Unity (.compute) read it. Resources bind by name.</summary>
/// <remarks>inlineSamplers: Unity binds no SamplerState objects; a sampler's name states its filter and wrap
/// (bilinear, clamp: the sampling every engine uses for SDK samplers).</remarks>
internal sealed class HlslDialect(Func<ShaderModule, string, string> name, bool rowVectors, bool inlineSamplers = false) : ShaderDialect
{
    // Unreal uploads matrices for row vectors (v * M); Unity for column vectors (M * v).
    public override string Transform(string matrix, string vector) => rowVectors ? $"mul({vector},{matrix})" : $"mul({matrix},{vector})";
    public override string TextureSize(ShaderModule module, ShaderResource resource) => $"LiberaTextureSize_{ResourceName(module, resource)}()";
    public override string Count(ShaderModule module, ShaderResource resource) => $"LiberaCount_{ResourceName(module, resource)}()";
    // InterlockedAdd is a statement with an out parameter; a helper makes it an expression like GLSL's atomicAdd.
    public override string AtomicAdd(ShaderModule module, ShaderResource resource, string index, string value) =>
        $"LiberaAtomicAdd_{ResourceName(module, resource)}({index},{value})";
    public override string AtomicCompareExchange(ShaderModule module, ShaderResource resource, string index, string compare, string value) =>
        $"LiberaAtomicCompareExchange_{ResourceName(module, resource)}({index},{compare},{value})";
    public override string AtomicOr(ShaderModule module, ShaderResource resource, string index, string value) =>
        $"LiberaAtomicOr_{ResourceName(module, resource)}({index},{value})";
    public override string AtomicMin(ShaderModule module, ShaderResource resource, string index, string value) =>
        $"LiberaAtomicMin_{ResourceName(module, resource)}({index},{value})";
    public override string AtomicMax(ShaderModule module, ShaderResource resource, string index, string value) =>
        $"LiberaAtomicMax_{ResourceName(module, resource)}({index},{value})";
    public override string Discard(ShaderStage stage) => "discard";
    public override string ResourceName(ShaderModule module, ShaderResource resource) => resource.BindingName ??
        (inlineSamplers && resource.Kind == ShaderResourceKind.Sampler ? name(module, resource.Name) + "_linear_clamp" : name(module, resource.Name));
    public override string ConstantName(ShaderModule module, ShaderConstant constant) => name(module, constant.Name);
    public override string Load(ShaderModule module, ShaderResource resource, string index) =>
        resource.Rows ? RowsLoad(ResourceName(module, resource), index) : $"{ResourceName(module, resource)}[{index}]";
    public override string Store(ShaderModule module, ShaderResource resource, string coord, string value) =>
        resource.Rows ? RowsStore(ResourceName(module, resource), coord, value) : $"{ResourceName(module, resource)}[{coord}]={value}";
    public override string SampleLevel(ShaderModule module, ShaderResource resource, string uv, string lod) =>
        $"{ResourceName(module, resource)}.SampleLevel({ResourceName(module, module.Resource(resource.Sampler ?? throw new InvalidDataException($"'{resource.Name}' has no sampler.")))},{uv},{lod})";
    public override string SampleGrad(ShaderModule module, ShaderResource resource, string uv, string acrossX, string acrossY) =>
        $"{ResourceName(module, resource)}.SampleGrad({ResourceName(module, module.Resource(resource.Sampler ?? throw new InvalidDataException($"'{resource.Name}' has no sampler.")))},{uv},{acrossX},{acrossY})";
    public override string Splat4(string value) => $"((float4)({value}))";
    public override string Unroll => "[unroll]";
    public override string Loop => "[loop]";

    public override IReadOnlyList<ShaderBinding> Declare(ShaderModule module, StringBuilder output, bool includeWritable, ShaderUsage usage, ShaderKernel? kernel)
    {
        var bindings = new List<ShaderBinding>();
        foreach (var resource in module.Resources)
        {
            if (resource.IsWritable && !includeWritable) continue;
            var engine = ResourceName(module, resource);
            output.Append(resource.Kind switch
            {
                ShaderResourceKind.Buffer => $"StructuredBuffer<{resource.ElementType}> {engine};",
                ShaderResourceKind.RwBuffer => $"RWStructuredBuffer<{resource.ElementType}> {engine};",
                ShaderResourceKind.Texture2D => $"Texture2D<float4> {engine};",
                ShaderResourceKind.RwTexture2D => $"RWTexture2D<float4> {engine};",
                ShaderResourceKind.Texture3D => $"Texture3D<float4> {engine};",
                ShaderResourceKind.RwTexture3D => $"RWTexture3D<float4> {engine};",
                _ => $"SamplerState {engine};"
            }).Append('\n');
            bindings.Add(new(resource.Name, engine, -1));
        }
        foreach (var constant in module.Constants)
        {
            var engine = ConstantName(module, constant);
            output.Append($"{constant.Type} {engine}{(constant.ArrayLength > 0 ? $"[{constant.ArrayLength}]" : "")};\n");
            bindings.Add(new(constant.Name, engine, -1));
        }
        DeclareRows(module, output, includeWritable, usage);
        foreach (var resource in module.Resources.Where(item => usage.Counted.Contains(item.Name)))
        {
            var engine = ResourceName(module, resource);
            output.Append($"uint LiberaCount_{engine}() {{ uint count, stride; {engine}.GetDimensions(count, stride); return count{RowsDivisor(module, resource)}; }}\n");
        }
        foreach (var engine in module.Resources.Where(item => usage.Measured.Contains(item.Name)).Select(item => ResourceName(module, item)))
            output.Append($"float2 LiberaTextureSize_{engine}() {{ uint width, height; {engine}.GetDimensions(width, height); return float2(width, height); }}\n");
        foreach (var resource in module.Resources.Where(item => usage.Atomic.Contains(item.Name)))
        {
            var engine = ResourceName(module, resource);
            output.Append($"uint LiberaAtomicAdd_{engine}(uint index, uint value) {{ uint original; InterlockedAdd({engine}[index], value, original); return original; }}\n");
            output.Append($"uint LiberaAtomicCompareExchange_{engine}(uint index, uint compare, uint value) {{ uint original; InterlockedCompareExchange({engine}[index], compare, value, original); return original; }}\n");
            output.Append($"uint LiberaAtomicOr_{engine}(uint index, uint value) {{ uint original; InterlockedOr({engine}[index], value, original); return original; }}\n");
            if (usage.AtomicMinMax.Contains(resource.Name))
            {
                output.Append($"uint LiberaAtomicMin_{engine}(uint index, uint value) {{ uint original; InterlockedMin({engine}[index], value, original); return original; }}\n");
                output.Append($"uint LiberaAtomicMax_{engine}(uint index, uint value) {{ uint original; InterlockedMax({engine}[index], value, original); return original; }}\n");
            }
        }
        return bindings;
    }

    public override string Entry(ShaderKernel kernel) =>
        $"[numthreads({kernel.Threads[0]},{kernel.Threads[1]},{kernel.Threads[2]})]\nvoid {kernel.Name}(uint3 id : SV_DispatchThreadID)\n{{\n    {kernel.Name}Main(id);\n}}\n";

    public override string Varyings(ShaderPass pass)
    {
        var text = new StringBuilder().Append($"struct {pass.VaryingsType}\n{{\n    float4 position : SV_POSITION;\n");
        for (var index = 0; index < pass.Varyings.Count; index++)
        {
            var varying = pass.Varyings[index];
            text.Append($"    {(varying.IsFlat ? "nointerpolation " : "")}{varying.Type} {varying.Name} : TEXCOORD{index};\n");
        }
        return text.Append("};\n").ToString();
    }

    public override string RasterEntry(ShaderPass pass, ShaderStage stage) =>
        $"{pass.VaryingsType} {pass.Name}VS(uint vertexId : SV_VertexID)\n{{\n    return {pass.Name}VertexMain(vertexId);\n}}\n" +
        (pass.State?.DepthOutput == true
            ? $"float {pass.Name}PS({pass.VaryingsType} input) : SV_Depth\n{{\n    return {pass.Name}PixelMain(input).x;\n}}\n"
            : pass.State?.DepthCompare == true
            ? $"float4 {pass.Name}PS({pass.VaryingsType} input, out float depth : SV_Depth) : SV_Target0\n{{\n    depth = {pass.Name}PixelDepth(input);\n    return {pass.Name}PixelMain(input);\n}}\n"
            : $"float4 {pass.Name}PS({pass.VaryingsType} input) : SV_Target0\n{{\n    return {pass.Name}PixelMain(input);\n}}\n");
}

/// <summary>
/// GLSL 4.50 for Godot's RenderingDevice (compute) and, with Material set, the
/// Godot shading language (gdshader). Resources bind by number in declaration
/// order (samplers are combined with their textures). Constants are push constants
/// (std430) when they fit Vulkan's guaranteed 128 bytes, else a std140 uniform
/// buffer "Parameters" at the binding after the resources.
/// </summary>
internal sealed class GlslDialect(bool material, bool include = false) : ShaderDialect
{
    private static readonly Dictionary<string, string> Language = new(StringComparer.Ordinal)
    {
        ["float2"] = "vec2", ["float3"] = "vec3", ["float4"] = "vec4",
        ["int2"] = "ivec2", ["int3"] = "ivec3", ["int4"] = "ivec4",
        ["uint2"] = "uvec2", ["uint3"] = "uvec3", ["uint4"] = "uvec4",
        ["bool2"] = "bvec2", ["bool3"] = "bvec3", ["bool4"] = "bvec4",
        ["float3x3"] = "mat3", ["float4x4"] = "mat4",
        ["lerp"] = "mix", ["frac"] = "fract", ["rsqrt"] = "inversesqrt", ["atan2"] = "atan",
        ["ddx"] = "dFdx", ["ddy"] = "dFdy", ["DeviceMemoryBarrier"] = "memoryBarrierBuffer"
    };

    public override string ResourceName(ShaderModule module, ShaderResource resource) => resource.BindingName ?? "_" + resource.Name;
    public override string ConstantName(ShaderModule module, ShaderConstant constant) => material ? "_" + constant.Name : "pc." + constant.Name;
    public override string Load(ShaderModule module, ShaderResource resource, string index) => resource.Kind switch
    {
        ShaderResourceKind.Texture2D => $"texelFetch({ResourceName(module, resource)},ivec2({index}),0)",
        ShaderResourceKind.RwTexture2D => $"imageLoad({ResourceName(module, resource)},ivec2({index}))",
        ShaderResourceKind.Texture3D => $"texelFetch({ResourceName(module, resource)},ivec3({index}),0)",
        ShaderResourceKind.RwTexture3D => $"imageLoad({ResourceName(module, resource)},ivec3({index}))",
        _ when resource.Rows => RowsLoad(ResourceName(module, resource), index),
        _ => $"{ResourceName(module, resource)}[{index}]"
    };
    public override string Store(ShaderModule module, ShaderResource resource, string coord, string value) => resource.Kind switch
    {
        ShaderResourceKind.RwTexture2D => $"imageStore({ResourceName(module, resource)},ivec2({coord}),{value})",
        ShaderResourceKind.RwTexture3D => $"imageStore({ResourceName(module, resource)},ivec3({coord}),{value})",
        _ when resource.Rows => RowsStore(ResourceName(module, resource), coord, value),
        _ => $"{ResourceName(module, resource)}[{coord}]={value}"
    };
    public override string SampleLevel(ShaderModule module, ShaderResource resource, string uv, string lod) =>
        $"textureLod({ResourceName(module, resource)},{uv},float({lod}))";
    public override string SampleGrad(ShaderModule module, ShaderResource resource, string uv, string acrossX, string acrossY) =>
        $"textureGrad({ResourceName(module, resource)},{uv},{acrossX},{acrossY})";
    public override string Splat4(string value) => $"vec4({value})";
    public override string Transform(string matrix, string vector) => $"({matrix}*{vector})";
    public override string TextureSize(ShaderModule module, ShaderResource resource) => $"vec2(textureSize({ResourceName(module, resource)},0))";
    public override string Count(ShaderModule module, ShaderResource resource) => $"uint({ResourceName(module, resource)}.length()){RowsDivisor(module, resource)}";
    public override string AtomicAdd(ShaderModule module, ShaderResource resource, string index, string value) =>
        $"atomicAdd({ResourceName(module, resource)}[{index}],{value})";
    public override string AtomicCompareExchange(ShaderModule module, ShaderResource resource, string index, string compare, string value) =>
        $"atomicCompSwap({ResourceName(module, resource)}[{index}],{compare},{value})";
    public override string AtomicOr(ShaderModule module, ShaderResource resource, string index, string value) =>
        $"atomicOr({ResourceName(module, resource)}[{index}],{value})";
    public override string AtomicMin(ShaderModule module, ShaderResource resource, string index, string value) =>
        $"atomicMin({ResourceName(module, resource)}[{index}],{value})";
    public override string AtomicMax(ShaderModule module, ShaderResource resource, string index, string value) =>
        $"atomicMax({ResourceName(module, resource)}[{index}],{value})";
    // A vertex stage still compiles the (unused) pixel functions; discard is only legal in fragment shaders.
    public override string Discard(ShaderStage stage) => stage == ShaderStage.Vertex ? "" : "discard";
    // The same for screen derivatives, which only fragment shaders have: 0 in the pixel functions that a vertex stage never calls.
    public override string ForStage(string body, ShaderStage stage) => stage != ShaderStage.Vertex ? body
        : new[] { "dFdx", "dFdy", "fwidth" }.Aggregate(body, (text, name) => PortableSource.ExpandCalls(text, name, arguments => $"(({arguments[0]})*0.0)"));
    public override string Unroll => "";
    public override string Loop => "";
    public override string MapLanguage(string code) => PortableSource.ReplaceIdentifiers(code, Language);

    // HLSL intrinsics GLSL lacks, with HLSL's meaning (fmod truncates; as* reinterpret bits).
    // Guarded: one Godot material can include several generated libraries. A .gdshaderinc for a project's own shaders goes
    // without them, as the project may have a function of the same name.
    public override string Prelude => include ? "" : StandIns;

    /// <summary>The functions that this text calls and only the stand-ins have: an include does not compile with them (#525).</summary>
    public static string[] MissingInAnInclude(string text)
    {
        var names = Regex.Matches(StandIns, @"^\w+ (\w+)\(", RegexOptions.Multiline).Select(match => match.Groups[1].Value).ToHashSet(StringComparer.Ordinal);
        return [.. Regex.Matches(PortableSource.BlankComments(text), @"\b(\w+)\s*\(").Select(match => match.Groups[1].Value).Where(names.Contains).Distinct()];
    }

    private const string StandIns = """
#ifndef LIBERA_SDK_PRELUDE
#define LIBERA_SDK_PRELUDE
float saturate(float x) { return clamp(x, 0.0, 1.0); }
vec2 saturate(vec2 x) { return clamp(x, vec2(0.0), vec2(1.0)); }
vec3 saturate(vec3 x) { return clamp(x, vec3(0.0), vec3(1.0)); }
vec4 saturate(vec4 x) { return clamp(x, vec4(0.0), vec4(1.0)); }
float fmod(float a, float b) { return a - b * trunc(a / b); }
vec2 fmod(vec2 a, vec2 b) { return a - b * trunc(a / b); }
vec3 fmod(vec3 a, vec3 b) { return a - b * trunc(a / b); }
vec4 fmod(vec4 a, vec4 b) { return a - b * trunc(a / b); }
uint asuint(float x) { return floatBitsToUint(x); }
uvec2 asuint(vec2 x) { return floatBitsToUint(x); }
uvec3 asuint(vec3 x) { return floatBitsToUint(x); }
uvec4 asuint(vec4 x) { return floatBitsToUint(x); }
uint asuint(int x) { return uint(x); }
uvec2 asuint(ivec2 x) { return uvec2(x); }
uvec3 asuint(ivec3 x) { return uvec3(x); }
uvec4 asuint(ivec4 x) { return uvec4(x); }
uint asuint(uint x) { return x; }
uvec2 asuint(uvec2 x) { return x; }
uvec3 asuint(uvec3 x) { return x; }
uvec4 asuint(uvec4 x) { return x; }
int asint(float x) { return floatBitsToInt(x); }
ivec2 asint(vec2 x) { return floatBitsToInt(x); }
ivec3 asint(vec3 x) { return floatBitsToInt(x); }
ivec4 asint(vec4 x) { return floatBitsToInt(x); }
int asint(uint x) { return int(x); }
ivec2 asint(uvec2 x) { return ivec2(x); }
ivec3 asint(uvec3 x) { return ivec3(x); }
ivec4 asint(uvec4 x) { return ivec4(x); }
int asint(int x) { return x; }
ivec2 asint(ivec2 x) { return x; }
ivec3 asint(ivec3 x) { return x; }
ivec4 asint(ivec4 x) { return x; }
float asfloat(uint x) { return uintBitsToFloat(x); }
vec2 asfloat(uvec2 x) { return uintBitsToFloat(x); }
vec3 asfloat(uvec3 x) { return uintBitsToFloat(x); }
vec4 asfloat(uvec4 x) { return uintBitsToFloat(x); }
float asfloat(int x) { return intBitsToFloat(x); }
vec2 asfloat(ivec2 x) { return intBitsToFloat(x); }
vec3 asfloat(ivec3 x) { return intBitsToFloat(x); }
vec4 asfloat(ivec4 x) { return intBitsToFloat(x); }
float asfloat(float x) { return x; }
vec2 asfloat(vec2 x) { return x; }
vec3 asfloat(vec3 x) { return x; }
vec4 asfloat(vec4 x) { return x; }
bool isfinite(float x) { return abs(x) <= 3.402823466e38; }
bvec2 isfinite(vec2 x) { return lessThanEqual(abs(x), vec2(3.402823466e38)); }
bvec3 isfinite(vec3 x) { return lessThanEqual(abs(x), vec3(3.402823466e38)); }
bvec4 isfinite(vec4 x) { return lessThanEqual(abs(x), vec4(3.402823466e38)); }
#endif
""";

    public const int PushConstantLimit = 128;

    /// <summary>Size of the constants as a std430 block; arrays of non-vec4 types are rejected (std140 would pad them).</summary>
    /// <remarks>A bool is 4 bytes in both layouts. A float3x3 (mat3) is three vec3 columns, each padded to a vec4:
    /// 48 bytes, aligned to 16, in std140 and std430 alike.</remarks>
    public static int ConstantBlockSize(ShaderModule module)
    {
        var offset = 0;
        var largest = 4;
        foreach (var constant in module.Constants)
        {
            var (size, align) = constant.Type switch
            {
                "float" or "int" or "uint" or "bool" => (4, 4),
                "float2" or "int2" or "uint2" or "bool2" => (8, 8),
                "float3" or "int3" or "uint3" or "bool3" => (12, 16),
                "float4" or "int4" or "uint4" or "bool4" => (16, 16),
                "float3x3" => (48, 16),
                "float4x4" => (64, 16),
                _ => throw new InvalidDataException($"Shader module '{module.Id}': constant type '{constant.Type}' has no GLSL layout.")
            };
            if (constant.ArrayLength > 0)
            {
                if (align != 16 || size % 16 != 0)
                    throw new InvalidDataException($"Shader module '{module.Id}': array constant '{constant.Name}' must be float4/int4/uint4/bool4/float3x3/float4x4.");
                size *= constant.ArrayLength;
            }
            offset = (offset + align - 1) / align * align + size;
            largest = Math.Max(largest, align);
        }
        return (offset + largest - 1) / largest * largest;
    }

    public override IReadOnlyList<ShaderBinding> Declare(ShaderModule module, StringBuilder output, bool includeWritable, ShaderUsage usage, ShaderKernel? kernel)
    {
        var bindings = new List<ShaderBinding>();
        var slot = 0;
        foreach (var resource in module.Resources)
        {
            if (resource.Kind == ShaderResourceKind.Sampler || (resource.IsWritable && !includeWritable)) continue;
            var engine = ResourceName(module, resource);
            if (material)
            {
                // Godot materials: textures are uniforms; buffers are not available.
                if (!resource.IsTexture)
                    throw new InvalidDataException($"Shader module '{module.Id}': Godot materials cannot declare '{resource.Name}'; supply it in the material snippet.");
                output.Append(resource.Is3D ? $"uniform sampler3D {engine} : filter_linear, repeat_disable;\n"
                    : $"uniform sampler2D {engine} : filter_linear, repeat_enable;\n");
                bindings.Add(new(resource.Name, engine, -1));
                continue;
            }
            var access = resource.IsWritable && !usage.ReadWritable.Contains(resource.Name) ? "writeonly " : resource.IsWritable ? "" : "readonly ";
            output.Append(resource.Kind switch
            {
                ShaderResourceKind.Buffer or ShaderResourceKind.RwBuffer =>
                    $"layout(set=0,binding={slot},std430) {access}buffer {resource.Name}Block {{ {MapLanguage(resource.ElementType!)} {engine}[]; }};",
                ShaderResourceKind.Texture2D => $"layout(set=0,binding={slot}) uniform sampler2D {engine};",
                ShaderResourceKind.Texture3D => $"layout(set=0,binding={slot}) uniform sampler3D {engine};",
                ShaderResourceKind.RwTexture3D => $"layout(set=0,binding={slot},{kernel?.FormatOf(resource) ?? resource.Format}) uniform {access}image3D {engine};",
                _ => $"layout(set=0,binding={slot},{kernel?.FormatOf(resource) ?? resource.Format}) uniform {access}image2D {engine};"
            }).Append('\n');
            bindings.Add(new(resource.Name, engine, slot++));
        }
        if (module.Constants.Count != 0)
        {
            if (material)
            {
                foreach (var constant in module.Constants)
                {
                    output.Append($"uniform {MapLanguage(constant.Type)} _{constant.Name}{(constant.ArrayLength > 0 ? $"[{constant.ArrayLength}]" : "")};\n");
                    bindings.Add(new(constant.Name, "_" + constant.Name, -1));
                }
            }
            else
            {
                var uniformBuffer = ConstantBlockSize(module) > PushConstantLimit;
                output.Append(uniformBuffer
                    ? $"layout(set=0,binding={slot},std140) uniform Parameters\n{{\n"
                    : "layout(push_constant,std430) uniform Parameters\n{\n");
                if (uniformBuffer) bindings.Add(new("Parameters", "Parameters", slot));
                foreach (var constant in module.Constants)
                {
                    output.Append($"    {MapLanguage(constant.Type)} {constant.Name}{(constant.ArrayLength > 0 ? $"[{constant.ArrayLength}]" : "")};\n");
                    bindings.Add(new(constant.Name, "pc." + constant.Name, -1));
                }
                output.Append("} pc;\n");
            }
        }
        if (!material) DeclareRows(module, output, includeWritable, usage);
        return bindings;
    }

    public override string Entry(ShaderKernel kernel) => $"void main()\n{{\n    {kernel.Name}Main(gl_GlobalInvocationID);\n}}\n";

    public override string Varyings(ShaderPass pass)
    {
        var text = new StringBuilder().Append($"struct {pass.VaryingsType}\n{{\n    vec4 position;\n");
        foreach (var varying in pass.Varyings) text.Append($"    {MapLanguage(varying.Type)} {varying.Name};\n");
        return text.Append("};\n").ToString();
    }

    public override string RasterEntry(ShaderPass pass, ShaderStage stage)
    {
        if (stage == ShaderStage.All) throw new InvalidDataException("GLSL raster entries are emitted one stage at a time.");
        var text = new StringBuilder();
        var direction = stage == ShaderStage.Vertex ? "out" : "in";
        for (var index = 0; index < pass.Varyings.Count; index++)
        {
            var varying = pass.Varyings[index];
            text.Append($"layout(location={index}) {(varying.IsFlat ? "flat " : "")}{direction} {MapLanguage(varying.Type)} libera_{varying.Name};\n");
        }
        if (stage == ShaderStage.Vertex)
        {
            text.Append($"void main()\n{{\n    {pass.VaryingsType} o={pass.Name}VertexMain(uint(gl_VertexIndex));\n    gl_Position=o.position;\n");
            foreach (var varying in pass.Varyings) text.Append($"    libera_{varying.Name}=o.{varying.Name};\n");
            return text.Append("}\n").ToString();
        }
        var depth = pass.State?.DepthOutput == true;
        text.Append($"{(depth ? "" : "layout(location=0) out vec4 libera_target;\n")}void main()\n{{\n    {pass.VaryingsType} i;\n    i.position=gl_FragCoord;\n");
        foreach (var varying in pass.Varyings) text.Append($"    i.{varying.Name}=libera_{varying.Name};\n");
        return text.Append(depth ? $"    gl_FragDepth={pass.Name}PixelMain(i).x;\n}}\n" : (pass.State?.DepthCompare == true ? $"    gl_FragDepth={pass.Name}PixelDepth(i);\n" : "") +
            $"    libera_target={pass.Name}PixelMain(i);\n}}\n").ToString();
    }
}
