using System.Diagnostics;
using System.Text.RegularExpressions;
using LiberaFx.Shaders;
using LiberaFx.Shaders.Backends;

namespace LiberaFx.Tests;

/// <summary>Libera Shader SDK: portable source rules, built-in backends, and freshness of committed outputs.</summary>
internal static partial class ShaderSdkTests
{
    private static readonly Regex Leftover = new(@"\bLIBERA_(LOAD|STORE|SAMPLE_LEVEL|CONST|SPLAT4|INSERT|DECLARATIONS|KERNELS|CONTEXT_PARAMS|CONTEXT_ARGS|EACH|UNROLL|LOOP)\b");

    public static void Run()
    {
        Lint();
        Expansion();
        Markers();
        Registry();

        var root = RepositoryRoot();
        Dialect(root);
        DeterministicMathScan(root);
        var modules = ShaderModule.LoadAll(Path.Combine(root, "Core/Shared/Shaders"));
        PluginBackends(modules);
        Documented(root);
        var shaders = ShaderGenerator.Generate(modules, BuiltInShaderBackends.CreateRegistry());
        Require(shaders.Count(item => item.Module.Id == "procedural") == 6, "The procedural module has 6 outputs.");
        // W6-1: the World Field library for Unreal materials.
        var worldField = shaders.Where(item => item.Module.Id == "world-field").ToArray();
        Require(worldField.Length == 1 && worldField[0].Backend.Id == "unreal" && worldField[0].Profile == ShaderProfiles.Material &&
            worldField[0].AllText().Contains("float4 LiberaWorldFieldRead(uint field, uint selector, float3 effectPosition)", StringComparison.Ordinal) &&
            !worldField[0].AllText().Contains("GetDimensions", StringComparison.Ordinal),
            "The World Field module is one Unreal function library, with no GetDimensions.");
        // W6-2 / W6-3: atomics. HLSL wraps the Interlocked statements in expression helpers.
        var reduce = shaders.Single(item => item.Module.Id == "gpu-field-reduce" && item.Backend.Id == "unreal").AllText();
        Require(reduce.Contains("InterlockedCompareExchange(LiberaGpuFieldReduceCells[index], compare, value, original)", StringComparison.Ordinal) &&
            reduce.Contains("LiberaAtomicCompareExchange_LiberaGpuFieldReduceCells(base,0u,key + 1u)", StringComparison.Ordinal),
            "LIBERA_ATOMIC_COMPARE_EXCHANGE becomes an HLSL helper call.");
        Require(PortableSource.Check("uint point = 0u;").Count != 0, "HLSL reserved words are rejected as names.");
        // FXC compiles a function again for each place that calls it: the large column read has one (#577).
        Require(shaders.Where(item => item.Module.Id == "gpu-particle" && item.Backend.Id != "godot").All(item =>
                Regex.Matches(item.Output.Content, @"= LiberaPointSetReadColumn\(").Count == 1 && Regex.Matches(item.Output.Content, @"\bLiberaPointSetReadColumn\(").Count == 2),
            "The GPU particle shader reads the columns of a Point Set from one place.");
        // Imports: the GPU particle interpreters share GpuSupport/GpuInterpreterCore (and World Field) on every engine,
        // once a shader: Godot writes one GLSL text a kernel (gpu-particle: Simulate and ClearEvents, #175),
        // Unity the GPU particles a second time, for Direct3D 12 (#577).
        foreach (var id in new[] { "gpu-particle", "gpu-render-graph" })
        {
            var outputs = shaders.Where(item => item.Module.Id == id).ToArray();
            Require(outputs.Length == 3 && outputs.All(item =>
                    Regex.Matches(item.AllText(), @"\bLiberaGpuPureOperation\(uint op").Count == (item.Backend.Id switch { "godot" => item.Module.Kernels.Count, "unity" when id == "gpu-particle" => 2, _ => 1 }) &&
                    item.AllText().Contains("LiberaGpuCurlNoise", StringComparison.Ordinal) &&
                    item.AllText().IndexOf("struct LiberaParticle", StringComparison.Ordinal) <
                    item.AllText().IndexOf(item.Backend.Id == "unreal" ? (id == "gpu-particle" ? "LiberaGpuParticles;" : "LiberaGpuRenderParticles;") : "LiberaGpuPureOperation(", StringComparison.Ordinal)),
                $"{id} imports the interpreter core once per engine, with its struct ahead of the declarations.");
        }
        Require(shaders.Single(item => item.Module.Id == "gpu-particle" && item.Backend.Id == "unreal").AllText()
            .Contains("LiberaWorldFieldRead(uint field, uint selector, float3 effectPosition)", StringComparison.Ordinal),
            "The simulation interpreter imports the World Field reader.");
        // #523: the search of a World Field is the largest function of the GPU particles; it is called from one place.
        Require(shaders.Where(item => item.Module.Id == "gpu-particle" && item.Backend.Id != "godot").All(item => Regex.Matches(item.Output.Content, @"found = LiberaWorldFieldSearch\(").Count == 1),
            "The GPU particle shader searches a World Field from one place.");
        foreach (var shader in shaders)
        {
            var name = $"{shader.Backend.Id}/{shader.Profile}";
            Require(shader.AllText().Contains("AUTO-GENERATED by Libera Shader SDK", StringComparison.Ordinal), $"{name} carries the SDK banner.");
            Require(!Leftover.IsMatch(shader.AllText()), $"{name} expands every intrinsic: {Leftover.Match(shader.AllText()).Value}");
            if (shader.Backend.Id == "godot")
                Require(!Regex.IsMatch(shader.AllText(), @"\b(float[234]|int[234]|uint[234]|lerp|frac)\b|\[unroll\]|\[loop\]"), $"{name} is GLSL, not HLSL.");
            // GLSL refuses these outside a fragment shader, also in a function that nothing calls. Only Godot has a GLSL compiler
            // (--shader-sdk-godot, in the godot suite), so the names are checked here.
            if (shader.Backend.Id == "godot" && shader.Profile != ShaderProfiles.Material)
                foreach (var (symbol, code) in GodotSources(shader.AllText()))
                    if (!symbol.EndsWith("Fragment", StringComparison.Ordinal))
                        Require(FragmentOnly.Match(Regex.Replace(code, "//[^\n]*", "")) is { Success: false }, $"{shader.Module.Id} {symbol} has nothing that only a fragment shader may have: {FragmentOnly.Match(code).Value}");
        }
        // Fluid 2D: 608 bytes of constants exceed the push-constant limit, so Godot reads a uniform buffer after the resources;
        // RenderFields overrides the image format of Output.
        var fluid = shaders.Single(item => item.Backend.Id == "godot" && item.Module.Id == "fluid-2d");
        Require(fluid.Output.Bindings.Where(item => item.Slot >= 0).Select(item => (item.Name, item.Slot)).SequenceEqual(
            [("Read0", 0), ("Read1", 1), ("Write0", 2), ("Write1", 3), ("Output", 4), ("WorldFieldData", 5), ("SourceMap", 6), ("Parameters", 7)]) &&
            fluid.AllText().Contains("layout(set=0,binding=7,std140) uniform Parameters", StringComparison.Ordinal) &&
            Regex.IsMatch(fluid.AllText(), @"kLbFluid2DRenderFields =\s*R""LFX\((?:(?!LFX"").)*binding=4,rgba32f", RegexOptions.Singleline) &&
            Regex.IsMatch(fluid.AllText(), @"kLbFluid2DRenderDye =\s*R""LFX\((?:(?!LFX"").)*binding=4,rgba16f", RegexOptions.Singleline),
            "Godot Fluid 2D binds its constants as a uniform buffer and RenderFields writes rgba32f.");
        var godotCompute = shaders.Single(item => item.Backend.Id == "godot" && item.Profile == ShaderProfiles.Compute && item.Module.Id == "procedural");
        Require(godotCompute.Output.Bindings.Where(item => item.Slot >= 0).Select(item => (item.Name, item.Slot)).SequenceEqual(
            [("Rows", 0), ("Output", 1), .. Enumerable.Range(0, LiberaFx.Models.Graph.LimitRegistry.Count("material-textures")).Select(slot => ("Texture_" + slot, 2 + slot))]),
            "Godot binds the procedural resources by number in declaration order, each texture of a repeated resource with its own.");
        Require(godotCompute.AllText().Contains("writeonly image2D _Output", StringComparison.Ordinal), "A store-only image is writeonly.");
        // 3D textures (texture3D / rwTexture3D) are a general resource kind: the Fluid 3D volume copy writes two, the ray march samples them.
        string Generated(string module, string backend) => shaders.Single(item => item.Module.Id == module && item.Backend.Id == backend).AllText();
        var copyGodot = shaders.Single(item => item.Backend.Id == "godot" && item.Module.Id == "fluid-3d-volume-texture");
        Require(copyGodot.Output.Bindings.Where(item => item.Slot >= 0).Select(item => (item.Name, item.Slot)).SequenceEqual(
                [("Published", 0), ("Fields", 1), ("Heat", 2)]) &&
            copyGodot.AllText().Contains("layout(set=0,binding=1,rgba16f) uniform writeonly image3D _Fields;", StringComparison.Ordinal) &&
            copyGodot.AllText().Contains("imageStore(_Fields,ivec3(id),", StringComparison.Ordinal),
            "Godot: an rwTexture3D is an image3D with its format, stored through ivec3.");
        Require(Generated("fluid-3d-volume-texture", "unreal").Contains("RWTexture3D<float4> LiberaFluid3DTextureFields;", StringComparison.Ordinal) &&
            Generated("fluid-3d-volume-texture", "unity").Contains("RWTexture3D<float4> _Heat;", StringComparison.Ordinal),
            "HLSL: an rwTexture3D is an RWTexture3D.");
        Require(Generated("fluid-3d-volume", "unreal").Contains("Texture3D<float4> LiberaFluid3DVolumeFields;", StringComparison.Ordinal) &&
            Generated("fluid-3d-volume", "unity").Contains("_Heat.SampleLevel(_Linear_linear_clamp,", StringComparison.Ordinal) &&
            Generated("fluid-3d-volume", "godot").Contains("layout(set=0,binding=1) uniform sampler3D _Heat;", StringComparison.Ordinal) &&
            Generated("fluid-3d-volume", "godot").Contains("textureLod(_Fields,", StringComparison.Ordinal),
            "A texture3D samples with a float3 uvw on every backend.");
        Require(Throws(() => ShaderModule.Load(Fixture3D("""{ "name": "Volume", "kind": "rwTexture3D" }"""))),
            "An rwTexture3D needs a format.");
        // GPU particles: Scene Depth is the only texture (#535); buffers the kernel only reads are SRVs.
        var particle = shaders.Single(item => item.Module.Id == "gpu-particle" && item.Backend.Id == "unreal").Output.Content; // without its .cpp of the module
        Require(Regex.Matches(particle, @"\bTexture2D<").Count == 1 &&
            Regex.Matches(particle, @"\bRWStructuredBuffer<").Count == 4 && Regex.Matches(particle, @"(?<!RW)StructuredBuffer<").Count == 4,
            "The GPU particle kernel binds 1 texture, 4 read-only (#274 Instances) and 4 read-write buffers (#175 Events, #212 SpawnState).");
        Require(Generated("gpu-particle", "godot").Contains("readonly buffer FieldMappingsBlock", StringComparison.Ordinal),
            "Godot declares the read-only GPU particle buffers readonly.");
        var unreal = shaders.Single(item => item.Backend.Id == "unreal" && item.Profile == ShaderProfiles.Compute && item.Module.Id == "procedural");
        Require(unreal.Output.Bindings.Any(item => item.EngineName == "LiberaProceduralStepCount"), "Unreal names take the module prefix.");
        var manifests = ShaderGenerator.Manifests(shaders);
        Require(manifests.Count == 3 && manifests.Values.All(text => text.Contains($"\"shaderAbi\": {ShaderSdk.ShaderAbi}", StringComparison.Ordinal)),
            "Each backend gets a manifest with the shader ABI.");
        // Godot: the header only declares the constants; the shader text is in the generated .cpp beside it, which the manifest
        // lists under "sources" so the GDExtension build compiles it.
        // #284: a material may be the .gdshaderinc itself, for a project's own shaders.
        var include = shaders.Single(item => item.Backend.Id == "godot" && item.Module.Id == "exposure");
        var screen = shaders.Single(item => item.Backend.Id == "godot" && item.Module.Id == "post-modules"); // #526: its materials are files of the addon
        Require(screen.Output.Path == "shaders/post_process/post_modules.gdshaderinc" && screen.Output.Sources.Count == 0, "The Godot screen modules are an include.");
        Require(include.Output.Path == "shaders/params/exposure.gdshaderinc" && include.Output.Sources.Count == 0 &&
            include.Output.Content.Contains("vec3 LiberaExposureCompensation(vec3 light, float exposure, float compensation)", StringComparison.Ordinal) &&
            include.Output.Content.TrimEnd().EndsWith("#endif", StringComparison.Ordinal), "The Godot exposure helper is a guarded include.");
        // #525: a word that only the stand-ins have is found here, and not first by Godot. Elsewhere it is fine.
        foreach (var (call, refused) in new[] { ("saturate(x)", true), ("fmod(x, 2.0)", true), ("clamp(x, 0.0, 1.0)", false), ("x; // saturate(x)", false) })
        {
            var module = include.Module with { SourceText = include.Module.SourceText + $"\nfloat LiberaProbe(float x)\n{{\n    return {call};\n}}\n" };
            Require(Throws(() => include.Backend.Emit(module, ShaderProfiles.Material, ShaderEmitContext.Current)) == refused, $"A Godot include with {call}: refused = {refused}.");
        }
        Require(shaders.Where(item => item.Backend.Id == "godot" && item != include && item != screen).All(item =>
                item.Output.Sources[0].Path == item.Output.Path[..^2] + ".cpp" &&
                item.Output.Sources.Skip(1).All(source => source.Path.EndsWith("Module.generated.cpp", StringComparison.Ordinal)) &&
                !item.Output.Content.Contains("R\"LFX(", StringComparison.Ordinal) &&
                Regex.Matches(item.Output.Content, @"^extern const char\* const kLb\w+;$", RegexOptions.Multiline).Count ==
                    Regex.Matches(item.Output.Sources[0].Content, @"^const char\* const kLb\w+ =$", RegexOptions.Multiline).Count &&
                manifests[Path.Combine("Plugins/Godot", ShaderSdk.ManifestFileName)].Contains(
                    $"\"sources\": [\n        \"{item.Output.Sources[0].Path}\"", StringComparison.Ordinal)),
            "Godot headers declare the constants extern and the manifest lists the .cpp that defines them.");
        // #574: a module that Core's work lists name has its parameter struct, shader classes and tables in a .cpp of the Unreal plugin.
        var listed = shaders.Where(item => item.Backend.Id == "unreal" && item.Output.Sources.Count != 0).ToArray();
        Require(listed.Any(item => item.Module.Id == "gpu-particle-sort") && listed.All(item => item.Profile == ShaderProfiles.Compute &&
                item.Output.Sources is [var source] && source.Path.EndsWith("Module.generated.cpp", StringComparison.Ordinal) &&
                source.Content.Contains($"const FLiberaGpuModule& {item.Module.Prefix}Module()", StringComparison.Ordinal) &&
                item.Module.Kernels.All(kernel => source.Content.Contains($"LIBERA_GPU_WORK_KERNEL({item.Module.Prefix}, {kernel.Name}, ", StringComparison.Ordinal)) &&
                manifests.Single(entry => entry.Key.Contains("Unreal", StringComparison.Ordinal)).Value.Contains($"\"{source.Path}\"", StringComparison.Ordinal)),
            "Unreal's compute modules for work lists have one generated .cpp with every kernel, and the manifest lists it.");
        var second = shaders.Where(item => item.Output.Sources.Any(source => source.Path.EndsWith(".compute", StringComparison.Ordinal))).ToArray();
        Require(second.Length == 1 && second[0].Module.Id == "gpu-particle" && second[0].Backend.Id == "unity" &&
            second[0].Output.Sources is [{ Path: "Runtime/Resources/LiberaGpuParticleD3D12.compute" } dxc, { Path: "Runtime/Gpu/Modules/LiberaGpuParticleModule.generated.cs" }] && dxc.Content == "#pragma use_dxc\n" + second[0].Output.Content,
            "Only Unity's GPU particle shader is written a second time, with the same text for the DXC compiler (#577).");
        // The executors of work lists find a constant at the same place in both engines.
        string Work(string backend) => shaders.Single(item => item.Module.Id == "gpu-particle-sort" && item.Backend.Id == backend).Output.Sources.Single().Content;
        Require(Work("unity").Contains("new LiberaGpuModule(\"LiberaGpuParticleSort\", 80,", StringComparison.Ordinal) &&
            Work("unity").Contains("new LiberaGpuModule.Constant(\"_Camera\", true, 48, 32, true)", StringComparison.Ordinal) &&
            Work("unity").Contains("\"b16 b4 B8 b4 B4 B4\",", StringComparison.Ordinal) && // what a stand-in for each resource must be (#579)
            Work("unreal").Contains("LiberaGpuParticleSortCamera), 48, 32}", StringComparison.Ordinal) && Work("unreal").Contains("made.ConstantsSize = 80;", StringComparison.Ordinal),
            "The module files of the sort name its constants at their offsets, and Unity's the kinds of its resources.");
        var godotSort = shaders.Single(item => item.Module.Id == "gpu-particle-sort" && item.Backend.Id == "godot");
        Require(godotSort.Output.Sources is [_, var table] && table.Content.Contains("made{kernels, 7, 6, 80, 80}", StringComparison.Ordinal) &&
            Regex.Matches(table.Content, @"::kLbGpuParticleSort(\w+)\}").Select(match => match.Groups[1].Value).SequenceEqual(godotSort.Module.Kernels.Select(kernel => kernel.Name)),
            "Godot's module file of the sort has the text of every kernel, in the module's order.");
        // #225: Godot lends its own buffers to a module by the name of the resource. The names come with the module's header, in its order, and
        // GpuKeptBuffers takes no number, so a plugin that was not changed with a module does not compile.
        foreach (var item in shaders.Where(item => item.Backend.Id == "godot" && item.Output.Sources.Any(source => source.Path.EndsWith("Module.generated.cpp", StringComparison.Ordinal))))
        {
            var slots = Regex.Matches(item.Output.Content, @"^enum class (\w+)Slot : unsigned \{ (.+) \};$", RegexOptions.Multiline);
            Require(slots.Count == 1 && slots[0].Groups[2].Value.Split(", ").SequenceEqual(item.Module.Resources.Select(resource => resource.Name)),
                $"Godot's header of {item.Module.Id} names the place of every resource.");
        }
        // The step of the particles reads textures, so Godot's table says what each slot is. A module of buffers has no such list.
        var godotStep = shaders.Single(item => item.Module.Id == "gpu-particle" && item.Backend.Id == "godot");
        Require(Regex.Match(godotStep.Output.Sources[^1].Content, @"GpuWorkSlot slots\[\]\{(.+?)\};").Groups[1].Value.Split(", ").SequenceEqual(
                godotStep.Module.Resources.Select(resource => "GpuWorkSlot::" + resource.Kind switch
                    { ShaderResourceKind.Texture2D => "Texture", ShaderResourceKind.Sampler => "Sampler", _ => "Buffer" })) &&
            !godotSort.Output.Sources[1].Content.Contains("GpuWorkSlot", StringComparison.Ordinal),
            "Godot's module file of the particles names the kind of every slot.");
        Require(Compatibility(root) == ShaderSdk.ShaderAbi, "SDK/compatibility.json records the same shader ABI.");

        var stale = ShaderGenerator.Write(root, shaders, verify: true);
        Require(stale.Count == 0, "Committed shaders match the modules. Run: LiberaFxConverter shaders\n" + string.Join("\n", stale));

        // Textures of a list: a volume that an earlier dispatch wrote belongs to Unreal's graph, and a sampler repeats when its name says so.
        string Table(string id, string backend) => shaders.Single(item => item.Module.Id == id && item.Backend.Id == backend && item.Profile == ShaderProfiles.Compute)
            .Output.Sources.Single(source => source.Path.Contains("Module.generated.", StringComparison.Ordinal)).Content;
        Require(Table("fluid-3d-light", "unreal").Contains("SHADER_PARAMETER_RDG_TEXTURE(Texture3D, LiberaFluid3DLightEmbers)", StringComparison.Ordinal) &&
            Table("fluid-3d-light", "unreal").Contains("TEXT(\"LiberaFluid3DLight.Embers\"), FLiberaGpuModule::EKind::GraphTexture}", StringComparison.Ordinal) &&
            Table("fluid-3d-light", "unreal").Contains("FLiberaGpuModule::EKind::Sampler}", StringComparison.Ordinal) &&
            Table("fluid-3d-light", "godot").Contains("GpuWorkSlot::Texture, GpuWorkSlot::Texture, GpuWorkSlot::Texture, GpuWorkSlot::Sampler, GpuWorkSlot::Image, GpuWorkSlot::Image", StringComparison.Ordinal),
            "The light grid's tables have its volumes.");
        Require(Table("procedural", "unreal").Contains("SHADER_PARAMETER_SAMPLER(SamplerState, sampler_trilinear_repeat)", StringComparison.Ordinal) &&
            Table("procedural", "unreal").Contains("FLiberaGpuModule::EKind::SamplerRepeat}", StringComparison.Ordinal) &&
            Table("procedural", "unity").Contains("\"_Texture_11\"", StringComparison.Ordinal) && Table("procedural", "godot").Contains(", 32, 20, slots}", StringComparison.Ordinal),
            "The procedural tables have the textures of every slot, a repeating sampler and the declared constants.");

        LineEnds(root);
        LayoutKeys(listed.Select(item => (item.Module, item.Output)));
        var raster = Raster(root);
        CompileHlsl(shaders.Concat(raster).ToArray());
        Console.WriteLine("Shader SDK tests passed.");
    }

    // #574: Unreal's cache of compiled shaders takes only the first half of each member's name (UnrealShaderModule.LayoutKey). Two members that
    // change places must give another struct to that hash too, or the shader compiled before reads them the old way round without a word.
    private static void LayoutKeys(IEnumerable<(ShaderModule Module, ShaderOutput Output)> modules)
    {
        var output = new ShaderProfileOutput("Shaders/Private/Test.usf", ModulePath: "Test.generated.cpp");
        // What the engine's hash sees of a struct: macro, type, length and first half of each name.
        string Seen(ShaderModule module, bool key)
        {
            var text = UnrealShaderModule.Write(module, output, ShaderEmitContext.Current);
            var lines = Regex.Matches(text, @"^    SHADER_PARAMETER(\w*)\((.+), (\w+)(, \[\d+\])?\)", RegexOptions.Multiline);
            return string.Join("\n", lines.Where(line => key || !line.Groups[3].Value.EndsWith("LayoutKey", StringComparison.Ordinal))
                .Select(line => $"{line.Groups[1]} {line.Groups[2]} {line.Groups[3].Length} {line.Groups[3].Value[..(line.Groups[3].Length / 2)]}{line.Groups[4]}"));
        }
        var any = modules.First().Module with { Prefix = "LiberaGpuMetaball" };
        ShaderConstant one = new("ParticleBase", "uint"), two = new("OutputStride", "uint");
        ShaderResource left = new("SourceLeft", ShaderResourceKind.Buffer, "uint"), right = new("SourceNext", ShaderResourceKind.Buffer, "uint");
        var first = any with { Resources = [left, right], Constants = [one, two] };
        foreach (var (moved, what) in new[] { (first with { Constants = [two, one] }, "constants"), (first with { Resources = [right, left] }, "buffers") })
        {
            Require(Seen(first, key: false) == Seen(moved, key: false), $"Two {what} of one type and length that change places look the same to Unreal's hash.");
            Require(Seen(first, key: true) != Seen(moved, key: true), $"The layout key tells two orders of {what} apart.");
        }
        Require(Seen(first, key: true) == Seen(first with { Version = first.Version + 1 }, key: true), "The layout key depends on the members only.");
        foreach (var (module, own) in modules)
            Require(Regex.Matches(own.Sources[0].Content, @"^    SHADER_PARAMETER\(uint32, L[0-9a-f]{8}LayoutKey\)", RegexOptions.Multiline).Count == 1,
                $"Unreal's module '{module.Id}' has one layout key.");
    }

    // A checkout has LF or CRLF; the generated files may not depend on it. What reaches a generated file is a module's own files and the
    // raw literals of the generator, which the shader text of a Godot output has when it is cut into pieces.
    private static void LineEnds(string root)
    {
        var line = "float value = 1.0; // a line of an ordinary length\n";
        var unix = string.Concat(Enumerable.Repeat(line, 1000));
        string Cut(string content)
        {
            var text = new System.Text.StringBuilder();
            GodotShaderBackend.Raw(text, "kLbLong", content);
            return text.ToString();
        }
        var cut = Cut(unix);
        Require(Regex.Matches(cut, "R\"LFX\\(").Count > 3, "The text is long enough to be cut.");
        Require(cut == Cut(unix.Replace("\n", "\r\n")), "The cuts of a long shader text do not depend on its line ends.");

        var folder = Directory.CreateTempSubdirectory("libera-line-ends-");
        try
        {
            string From(string name, string end)
            {
                var copy = Directory.CreateDirectory(Path.Combine(folder.FullName, name)).FullName;
                foreach (var file in Directory.GetFiles(Path.Combine(root, "Tests/Fixtures/ShaderSdk/Raster")))
                    File.WriteAllText(Path.Combine(copy, Path.GetFileName(file)), File.ReadAllText(file).Replace("\r\n", "\n").Replace("\n", end));
                var shaders = ShaderGenerator.Generate([ShaderModule.Load(Path.Combine(copy, "Raster.shader.json"))], BuiltInShaderBackends.CreateRegistry());
                return string.Concat(shaders.Select(item => item.AllText()));
            }
            Require(From("lf", "\n") == From("crlf", "\r\n"), "A module gives the same files from LF and from CRLF.");

            // A module names files of its own folder. A neighbour whose name begins the same is another folder.
            string Refused(string from, string to)
            {
                var path = Path.Combine(folder.FullName, "lf", "Raster.shader.json");
                var text = File.ReadAllText(path);
                Require(text.Contains(from, StringComparison.Ordinal), $"The fixture has {from}.");
                File.WriteAllText(path, text.Replace(from, to));
                try { ShaderModule.Load(path); return ""; }
                catch (InvalidDataException error) { return error.Message; }
                finally { File.WriteAllText(path, text); }
            }
            Directory.CreateDirectory(Path.Combine(folder.FullName, "lf2"));
            File.Copy(Path.Combine(folder.FullName, "lf", "Raster.lsl"), Path.Combine(folder.FullName, "lf2", "Raster.lsl"));
            Require(Refused("\"Raster.lsl\"", "\"../lf2/Raster.lsl\"").Contains("leaves the module folder"), "A file of the neighbour folder is refused.");
            var wrong = Refused("\"blend\": \"", "\"blend\": \"un");
            Require(wrong.Contains("blend 'un") && wrong.Contains("premultiplied"), "A wrong blend is named with the words that are allowed: " + wrong);
        }
        finally { folder.Delete(true); }
    }

    private static IReadOnlyList<GeneratedShader> Raster(string root)
    {
        var module = ShaderModule.Load(Path.Combine(root, "Tests/Fixtures/ShaderSdk/Raster/Raster.shader.json"));
        var shaders = ShaderGenerator.Generate([module], BuiltInShaderBackends.CreateRegistry());
        Require(shaders.Count == 3, "The raster fixture has one output per engine.");
        string Of(string id) => shaders.Single(item => item.Backend.Id == id).AllText();
        var unreal = Of("unreal");
        Require(unreal.Contains("mul(float4(vertex.xyz,1.0),LiberaSdkFixtureViewProjection)", StringComparison.Ordinal) &&
            unreal.Contains("nointerpolation uint valid : TEXCOORD2;", StringComparison.Ordinal) &&
            unreal.Contains("RibbonVaryings RibbonVS(uint vertexId : SV_VertexID)", StringComparison.Ordinal),
            "Unreal: row-vector transform, flat integer varyings, VS/PS entries.");
        var unity = Of("unity");
        Require(unity.Contains("Shader \"Hidden/Libera/SdkRasterFixture\"", StringComparison.Ordinal) &&
            unity.Contains("Blend SrcAlpha [_LiberaDstBlend]", StringComparison.Ordinal) && unity.Contains("_LiberaDstBlend (", StringComparison.Ordinal) &&
            unity.Contains("#pragma vertex RibbonVS", StringComparison.Ordinal) &&
            unity.Contains("mul(_ViewProjection,float4(vertex.xyz,1.0))", StringComparison.Ordinal),
            "Unity: ShaderLab pass with state and a column-vector transform.");
        Require(unity.Contains("Cull Off ZWrite Off ZTest GEqual", StringComparison.Ordinal) &&
            new[] { unity, unreal }.All(text => text.Contains("float4 BesidePS(BesideVaryings input, out float depth : SV_Depth) : SV_Target0", StringComparison.Ordinal) &&
                text.Contains("depth = BesidePixelDepth(input);", StringComparison.Ordinal)),
            "depthCompare: the pass writes colour and gives the depth test its own depth.");
        var godot = GodotSources(Of("godot"));
        Require(godot.Keys.Order(StringComparer.Ordinal).SequenceEqual(["kLbRasterRibbonFragment", "kLbRasterRibbonVertex"]), "Godot: one vertex and one fragment source per pass that is for it.");
        Require(!Regex.IsMatch(godot["kLbRasterRibbonVertex"], @"\bdiscard\b") && godot["kLbRasterRibbonFragment"].Contains("discard;", StringComparison.Ordinal) &&
            godot["kLbRasterRibbonVertex"].Contains("layout(location=2) flat out uint libera_valid;", StringComparison.Ordinal) &&
            godot["kLbRasterRibbonVertex"].Contains("uint(_Vertices.length())", StringComparison.Ordinal) &&
            godot["kLbRasterRibbonVertex"].Contains("(pc.ViewProjection*vec4(vertex.xyz,1.0))", StringComparison.Ordinal),
            "Godot: discard only in the fragment stage, flat integer outputs, buffer length and M*v.");
        Require(PortableSource.Check("if(x) discard;").Count != 0 && PortableSource.Check("clip(a);").Count != 0, "Discard is written LIBERA_DISCARD.");
        return shaders;
    }

    // Every generated file of an output (Godot: the header and the .cpp with the shader text).
    private static string AllText(this GeneratedShader shader) => string.Concat(shader.Files.Select(file => file.Content));

    // Each source is one or more adjacent raw literals (the generator splits long text for MSVC).
    private static Dictionary<string, string> GodotSources(string header) =>
        Regex.Matches(header, @"const char\* const (\w+) =\n((?:R""LFX\(.*?\)LFX""\n)+);", RegexOptions.Singleline)
            .ToDictionary(match => match.Groups[1].Value, match => string.Concat(
                Regex.Matches(match.Groups[2].Value, @"R""LFX\((.*?)\)LFX""", RegexOptions.Singleline).Select(piece => piece.Groups[1].Value))[1..]);

    /// <summary>
    /// Compiles every Godot output and the hand-written compute GLSL in a real Godot: GLSL through RenderingDevice,
    /// gdshader through Shader.code (a broken canary proves errors are seen).
    /// </summary>
    public static void RunGodot(string godot)
    {
        var root = RepositoryRoot();
        var modules = ShaderModule.LoadAll(Path.Combine(root, "Core/Shared/Shaders"))
            .Append(ShaderModule.Load(Path.Combine(root, "Tests/Fixtures/ShaderSdk/Raster/Raster.shader.json")))
            .Append(ShaderModule.Load(Path.Combine(root, DialectFixture)));
        var shaders = ShaderGenerator.Generate(modules, BuiltInShaderBackends.CreateRegistry()).Where(item => item.Backend.Id == "godot");
        var project = Path.Combine(Path.GetTempPath(), "libera-shader-sdk-godot-" + Environment.ProcessId);
        var sources = Path.Combine(project, "sources");
        Directory.CreateDirectory(sources);
        try
        {
            var expected = new List<string>();
            foreach (var shader in shaders)
                foreach (var (symbol, code) in shader.Output.Sources.Count == 0 ? new() { ["include"] = shader.Output.Content } : GodotSources(shader.AllText()))
                {
                    var name = $"{shader.Module.Id}-{symbol}";
                    if (shader.Profile == ShaderProfiles.Material)
                    {
                        // Each material library is compiled with stage functions that call it, as its engine glue does.
                        var stages = shader.Module.Id switch
                        {
                            "fluid-2d-shading" => "\nvoid vertex()\n{\n    vec2 s=LiberaFluid2DSlope(0.0,1.0,0.0,1.0,vec2(0.01),vec2(1.0));\n    NORMAL=normalize(vec3(-s.x,1.0,-s.y));\n}\n" +
                                "void fragment()\n{\n    vec4 c=LiberaFluid2DShade(vec4(1.0),vec4(0.0),uint(1),0.5,normalize(NORMAL),VIEW,vec3(0.0,1.0,0.0));\n    ALBEDO=c.rgb; ALPHA=c.a;\n}\n",
                            // The GPU topology strip geometry (Godot's topology material places the corners in vertex(), from a texture).
                            // The Distortion Renderer's offset (ring and normal map) and the sprite flipbook, as their HLSL checks call them.
                            "distortion" => "\nvoid fragment()\n{\n    vec2 o=LiberaDistortionOffset(UV,vec2(1.0,0.0),vec2(0.0,1.0),vec2(0.5),false,0.03,1.0,0.65,0.25)+\n" +
                                "        LiberaDistortionOffset(UV,vec2(1.0,0.0),vec2(0.0,1.0),vec2(0.5),true,0.03,0.5,0.65,0.25);\n    ALBEDO=vec3(o,0.0);\n}\n",
                            "sprite-material" => "\nvoid fragment()\n{\n    vec2 uvA; vec2 uvB; float blend;\n    vec4 a=vec4(0.0,0.0,0.5,0.5); vec4 b=vec4(0.5,0.0,0.5,0.5);\n" +
                                "    LiberaFlipbookUV(UV,LiberaFlipbookRect(a),b,a.x,uvA,uvB,blend);\n    ALBEDO=LiberaFlipbookMix(vec4(uvA,0.0,1.0),vec4(uvB,0.0,1.0),blend).rgb;\n}\n",
                            // Vertex animation (#351, #574): the whole vertex step, as Godot's models call it.
                            "vertex-animation" => "\nvoid vertex()\n{\n    LiberaVertexAnimationMove(COLOR.r+TIME,UV2,vec4(24.0,1.0,1.0,UV.x>0.5 ? 1.0 : 0.0),vec3(0.0),vec3(1.0),VERTEX,NORMAL);\n}\n",
                            "exposure" => "\nvoid fragment()\n{\n    EMISSION=LiberaExposure(vec3(UV,0.0),0.5);\n}\n",
                            // #470: with Godot's reader of the water's picture, as a material uses it.
                            "water-fade" => "\nvoid fragment()\n{\n    ALBEDO=vec3(LIBERA_WATER);\n}\n",
                            // #526: every module of the screen, as a material of the canvas calls it.
                            "post-modules" => "\nvoid fragment()\n{\n    COLOR=LiberaPostDistortion(SCREEN_UV,LiberaPostDistortionFrom(SCREEN_UV,vec2(0.01)),0.0,0.5)+LiberaPostRadialBlurAlong(SCREEN_UV,FRAGCOORD.xy,vec4(0.1,0.1,2.0,1.0),1.0,24.0,vec3(1.0,0.0,1.0))+LiberaPostChromaticAberration(SCREEN_UV,0.01)+\n" +
                                "        LiberaPostNegative(SCREEN_UV,1.0,1.0)+LiberaPostVignette(SCREEN_UV,1.0)+LiberaPostFlash(SCREEN_UV,vec3(1.0),1.0);\n}\n",
                            "sdk-dialect-fixture" => "\nvoid fragment()\n{\n    ALBEDO=LiberaDialectShape(vec3(UV,0.0));\n}\n",
                            "gpu-topology-strip" => "\nvoid vertex()\n{\n    LiberaTopologyCorner corner=LiberaTopologyCornerAt(uint(VERTEX_ID),vec3(0.0),MODEL_MATRIX,vec4(CAMERA_POSITION_WORLD,1.0));\n" +
                                "    VERTEX=corner.position; NORMAL=corner.normal; COLOR=corner.color*float(corner.valid); UV=corner.uv+vec2(float(corner.segment),corner.along);\n}\n",
                            _ => "\nvoid fragment()\n{\n    ParticleMaterialValues p;\n    p.index=0.0; p.standard=vec4(0.0); p.color=vec4(1.0); p.custom0=vec4(0.0);\n" +
                                "    p.custom1=vec4(0.0); p.custom2=vec4(0.0); p.custom3=vec4(0.0);\n" +
                                "    p.spriteCurrent=vec4(0.0); p.spriteNext=vec4(0.0); p.spriteTime=vec4(0.0);\n" +
                                "    p.view=LiberaSceneView(SCREEN_UV,VERTEX,INV_PROJECTION_MATRIX); p.lodFade=vec4(0.0);\n    vec4 c=EvaluatePixel(UV,p);\n    ALBEDO=c.rgb; ALPHA=c.a;\n}\n"
                        };
                        // A library that reads engine data gets the engine's names first.
                        var reader = shader.Module.Id == "vertex-animation" ? "uniform sampler2D animation_texture : filter_nearest;\n"
                            : shader.Module.Id == "water-fade" ? "uniform float libera_metres_per_unit=1.0;\n" : "";
                        // The plugin puts the functions for colours in front of the materials that call them (CMakeLists.txt).
                        if (code.Contains("LiberaLinear(", StringComparison.Ordinal)) reader += File.ReadAllText(Path.Combine(root, "Plugins/Godot/shaders/libera_color.gdshaderinc")) + "\n";
                        File.WriteAllText(Path.Combine(sources, name + ".gdshader"), (shader.Module.Id == "post-modules" ? "shader_type canvas_item;\n" : "shader_type spatial;\n") + (shader.Module.Id == "exposure" ? "" : "render_mode unshaded;\n") + reader + code + stages);
                        expected.Add(name + ".gdshader");
                        continue;
                    }
                    var extension = symbol.EndsWith("Vertex", StringComparison.Ordinal) ? ".vert" : symbol.EndsWith("Fragment", StringComparison.Ordinal) ? ".frag" : ".comp";
                    File.WriteAllText(Path.Combine(sources, name + extension), code);
                    expected.Add(name + extension);
                }
            // The publish kernel is written by hand around the generated particle record.
            foreach (var file in Directory.GetFiles(Path.Combine(root, GodotShaders), "*.glsl.inc").Where(file => !file.Contains(".generated.", StringComparison.Ordinal)))
            {
                var name = Path.GetFileName(file).Split('.')[0] + ".comp";
                File.WriteAllText(Path.Combine(sources, name), RawLiterals(file));
                expected.Add(name);
            }
            File.WriteAllText(Path.Combine(sources, "canary.gdshader"), "shader_type spatial;\nvoid fragment() { ALBEDO = undefined_libera_symbol; }\n");
            File.WriteAllText(Path.Combine(project, "project.godot"), "config_version=5\n\n[application]\nconfig/name=\"LiberaShaderSdk\"\n\n[shader_globals]\nlibera_water_extent={\"type\": \"sampler2D\", \"value\": \"\"}\n");
            File.WriteAllText(Path.Combine(project, "check.gd"), GodotScript);
            // Godot prints shader errors on stderr: one pipe keeps them next to the marker of the source being compiled.
            // ArgumentList would re-quote the command for cmd, so pass the raw line. Linux (CI: a software Vulkan
            // driver under a virtual display) runs the same command through sh.
            ProcessStartInfo start;
            if (OperatingSystem.IsWindows())
                start = new ProcessStartInfo("cmd.exe", $"/s /c \"\"{godot}\" --path \"{project}\" --rendering-driver vulkan --script res://check.gd 2>&1\"");
            else
            {
                start = new ProcessStartInfo("/bin/sh");
                foreach (var argument in new[] { "-c", "\"$0\" --path \"$1\" --rendering-driver vulkan --script res://check.gd 2>&1", godot, project })
                    start.ArgumentList.Add(argument);
            }
            start.RedirectStandardOutput = true;
            start.RedirectStandardError = true;
            using var process = Process.Start(start)!;
            var stderr = process.StandardError.ReadToEndAsync();
            var log = process.StandardOutput.ReadToEnd() + "\n" + stderr.Result;
            if (!process.WaitForExit(120000)) { process.Kill(); throw new TimeoutException("Godot did not finish."); }
            if (Environment.GetEnvironmentVariable("LIBERAFX_SHADER_SDK_GODOT_LOG") == "1") Console.WriteLine(log);
            Require(log.Contains("LIBERA_DONE", StringComparison.Ordinal), "Godot ran the check script:\n" + log);
            // Attribute output to the source named by the latest marker.
            var current = "";
            var errors = new Dictionary<string, List<string>>();
            foreach (var line in log.Split('\n'))
            {
                var marker = Regex.Match(line, @"LIBERA_(?:BEGIN|OK|FAIL) (\S+)");
                if (line.Contains("LIBERA_BEGIN ", StringComparison.Ordinal)) current = marker.Groups[1].Value;
                if (line.Contains("LIBERA_FAIL ", StringComparison.Ordinal) || line.Contains("SHADER ERROR", StringComparison.Ordinal) ||
                    (line.Contains("ERROR", StringComparison.Ordinal) && current.EndsWith(".gdshader", StringComparison.Ordinal)))
                    (errors.TryGetValue(current, out var list) ? list : errors[current] = []).Add(line.Trim());
            }
            Require(errors.ContainsKey("canary.gdshader"), "The broken canary gdshader reports an error (the check is live):\n" + log);
            foreach (var name in expected)
            {
                Require(!errors.ContainsKey(name), $"Godot compiles {name}:\n" + string.Join("\n", errors.GetValueOrDefault(name) ?? []));
                Require(name.EndsWith(".gdshader", StringComparison.Ordinal) || log.Contains("LIBERA_OK " + name, StringComparison.Ordinal), $"Godot compiled {name}.");
            }
            Require(log.Contains("LIBERA_SAME 6", StringComparison.Ordinal), "Each module of the screen draws what its formula says (#526):\n" +
                string.Join("\n", log.Split('\n').Where(line => line.Contains("LIBERA_SAME", StringComparison.Ordinal) || line.Contains("LIBERA_DIFFERENT", StringComparison.Ordinal))));
            Console.WriteLine($"Godot compiled {expected.Count} shader source(s), and the six modules of the screen draw what they must.");
        }
        finally
        {
            Directory.Delete(project, recursive: true);
        }
    }

    private const string GodotShaders = "Plugins/Godot/src/Gpu/Shaders";
    private static readonly Regex FragmentOnly = new(@"\b(dFdx|dFdy|fwidth)(Fine|Coarse)?\s*\(|\bdiscard\b|\bgl_Frag\w+");

    // The text of a hand-written .inc as the C++ compiler reads it: its raw literals and those of its includes, in order.
    private static string RawLiterals(string file) => string.Concat(
        Regex.Matches(File.ReadAllText(file), @"^#include ""([^""]+)""\s*$|R""(\w*)\((.*?)\)\2""", RegexOptions.Singleline | RegexOptions.Multiline)
            .Select(match => match.Groups[1].Success ? RawLiterals(Path.Combine(Path.GetDirectoryName(file)!, match.Groups[1].Value)) : match.Groups[3].Value))
        .TrimStart();

    private const string GodotScript = """
extends SceneTree

var frames := 0

func _process(_delta: float) -> bool:
    frames += 1
    if frames == 2:
        check()
    return frames > 4

func check() -> void:
    var rd := RenderingServer.create_local_rendering_device()
    if rd == null:
        print("LIBERA_FAIL no-rendering-device")
    var holders := []
    for file in DirAccess.get_files_at("res://sources"):
        var code := FileAccess.get_file_as_string("res://sources/" + file)
        print("LIBERA_BEGIN ", file)
        if file.ends_with(".gdshader"):
            var shader := Shader.new()
            shader.code = code
            var material := ShaderMaterial.new()
            material.shader = shader
            holders.append(material)
            RenderingServer.force_sync()
            continue
        if rd == null:
            continue
        var stage := RenderingDevice.SHADER_STAGE_COMPUTE
        if file.ends_with(".vert"):
            stage = RenderingDevice.SHADER_STAGE_VERTEX
        elif file.ends_with(".frag"):
            stage = RenderingDevice.SHADER_STAGE_FRAGMENT
        var source := RDShaderSource.new()
        source.language = RenderingDevice.SHADER_LANGUAGE_GLSL
        source.set_stage_source(stage, code)
        var spirv := rd.shader_compile_spirv_from_source(source)
        var error := spirv.get_stage_compile_error(stage)
        if error != "":
            print("LIBERA_FAIL ", file, "
", error)
        else:
            print("LIBERA_OK ", file)
    print("LIBERA_BEGIN end")
    if rd != null:
        screen(rd)
    print("LIBERA_DONE")

# #526: a picture of noise through each module, against the formula of docs/design/post-process.md worked out here, without a shader.
const SIZE := Vector2i(96, 64)

func texture(rd: RenderingDevice, pixels: PackedByteArray) -> RID:
    var format := RDTextureFormat.new()
    format.width = SIZE.x
    format.height = SIZE.y
    format.format = RenderingDevice.DATA_FORMAT_R32G32B32A32_SFLOAT
    format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice.TEXTURE_USAGE_CAN_UPDATE_BIT
    return rd.texture_create(format, RDTextureView.new(), [pixels])

func draw(rd: RenderingDevice, module: String, pass_name: String, from: RID, buffer: RID, depth: RID, constants: PackedByteArray) -> PackedFloat32Array:
    var path: String = "res://sources/" + module.replace("*", pass_name)
    var source := RDShaderSource.new()
    source.source_vertex = FileAccess.get_file_as_string(path + "Vertex.vert")
    source.source_fragment = FileAccess.get_file_as_string(path + "Fragment.frag")
    var shader := rd.shader_create_from_spirv(rd.shader_compile_spirv_from_source(source))
    var blank := PackedByteArray()
    blank.resize(SIZE.x * SIZE.y * 16)
    var target := texture(rd, blank)
    var framebuffer := rd.framebuffer_create([target])
    var blend := RDPipelineColorBlendState.new()
    blend.attachments = [RDPipelineColorBlendStateAttachment.new()]
    var pipeline := rd.render_pipeline_create(shader, rd.framebuffer_get_format(framebuffer), -1, RenderingDevice.RENDER_PRIMITIVE_TRIANGLES,
        RDPipelineRasterizationState.new(), RDPipelineMultisampleState.new(), RDPipelineDepthStencilState.new(), blend)
    var state := RDSamplerState.new()
    state.min_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
    state.mag_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
    var sampler := rd.sampler_create(state)
    var uniforms: Array[RDUniform] = []
    for item in [from, buffer, depth]:
        var uniform := RDUniform.new()
        uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
        uniform.binding = uniforms.size()
        uniform.add_id(sampler)
        uniform.add_id(item)
        uniforms.append(uniform)
    var list := rd.draw_list_begin(framebuffer, RenderingDevice.DRAW_CLEAR_COLOR_0, PackedColorArray([Color.BLACK]))
    rd.draw_list_bind_render_pipeline(list, pipeline)
    rd.draw_list_bind_uniform_set(list, rd.uniform_set_create(uniforms, shader, 0), 0)
    rd.draw_list_set_push_constant(list, constants, constants.size())
    rd.draw_list_draw(list, false, 1, 3)
    rd.draw_list_end()
    rd.submit()
    rd.sync()
    return rd.texture_get_data(target, 0).to_float32_array()

# The picture at uv, with the filter and the clamped edge of the sampler.
func read(picture: PackedFloat32Array, uv: Vector2) -> Vector4:
    var at := uv.clamp(Vector2.ZERO, Vector2.ONE) * Vector2(SIZE) - Vector2(0.5, 0.5)
    var first := at.floor()
    var part := at - first
    var sum := Vector4.ZERO
    for corner: Vector2 in [Vector2(0, 0), Vector2(1, 0), Vector2(0, 1), Vector2(1, 1)]:
        var texel := Vector2i((first + corner).clamp(Vector2.ZERO, Vector2(SIZE) - Vector2.ONE))
        var lane := (texel.y * SIZE.x + texel.x) * 4
        var weight := (part.x if corner.x > 0.0 else 1.0 - part.x) * (part.y if corner.y > 0.0 else 1.0 - part.y)
        sum += Vector4(picture[lane], picture[lane + 1], picture[lane + 2], picture[lane + 3]) * weight
    return sum

# 0 in front of a blast that is 5 m away, 1 behind it.
func seen(depths: PackedFloat32Array, uv: Vector2) -> float:
    return smoothstep(5.0 - (0.3 + 0.12 * 5.0), 5.0, read(depths, uv).x)

func wanted(module: String, picture: PackedFloat32Array, offsets: PackedFloat32Array, depths: PackedFloat32Array, pixel: int, light: float, v: Array) -> Vector4:
    var uv := (Vector2(pixel % SIZE.x, floori(float(pixel) / SIZE.x)) + Vector2(0.5, 0.5)) / Vector2(SIZE)
    var from_centre := uv - Vector2(0.5, 0.5)
    var own := read(picture, uv)
    var colour := Vector3(own.x, own.y, own.z)
    match module:
        "Distortion":
            return read(picture, uv - Vector2(offsets[pixel * 4], offsets[pixel * 4 + 1]) * v[0])
        "RadialBlur": # the mean of the taps along the buffer's vector, without what stands in front of the blast (#556)
            var way := Vector2(offsets[pixel * 4], offsets[pixel * 4 + 1]) * 3.0 * seen(depths, uv)
            var mixed := pixel % SIZE.x * 0.06711056 + floori(float(pixel) / SIZE.x) * 0.00583715
            var grain := fposmod(52.9829189 * fposmod(mixed, 1.0), 1.0)
            var total := colour * 0.01
            var weight := 0.01
            for tap in int(v[1]):
                var part: float = (tap + grain) / v[1]
                var at := uv + way * part
                var there := read(picture, at)
                total += Vector3(there.x, there.y, there.z) * seen(depths, at) * (1.0 - part)
                weight += seen(depths, at) * (1.0 - part)
            if way.length_squared() > 0.0000000001:
                colour = colour.lerp(total / weight, v[0])
        "ChromaticAberration": # the strength is reached in the corners
            colour.x = read(picture, uv + from_centre * v[0] * sqrt(2.0)).x
            colour.z = read(picture, uv - from_centre * v[0] * sqrt(2.0)).z
        "Vignette": # nothing up to 0.35 of the way to a corner
            colour *= 1.0 - v[0] * smoothstep(0.35, 1.0, from_centre.length() * sqrt(2.0))
        "Flash":
            colour += Vector3(v[0], v[1], v[2]) / light
        "Negative":
            colour = colour.lerp((Vector3.ONE - colour * light).max(Vector3.ZERO) / light, v[0])
    return Vector4(colour.x, colour.y, colour.z, own.w)

func screen(rd: RenderingDevice) -> void:
    var random := RandomNumberGenerator.new()
    random.seed = 526
    var picture := PackedFloat32Array()
    var offsets := PackedFloat32Array()
    var blur := PackedFloat32Array() # as places add it up: the vector and 5 m times the weight, the weight
    var depths := PackedFloat32Array() # metres: the left third is nearer than the blast
    for texel in SIZE.x * SIZE.y:
        picture.append_array([random.randf() * 3.0, random.randf() * 3.0, random.randf() * 3.0, random.randf()])
        offsets.append_array([random.randf_range(-0.05, 0.05), random.randf_range(-0.05, 0.05), 0.0, 0.0])
        blur.append_array([offsets[texel * 4] * 3.0 * 0.5, offsets[texel * 4 + 1] * 3.0 * 0.5, 5.0 * 0.5, 0.5])
        depths.append_array([3.0 if texel % SIZE.x < SIZE.x / 3.0 else 8.0, 0.0, 0.0, 0.0])
    var from := texture(rd, picture.to_byte_array())
    var buffer := texture(rd, offsets.to_byte_array())
    var places := texture(rd, blur.to_byte_array())
    var depth := texture(rd, depths.to_byte_array())
    var same := 0
    for item in [["Distortion", [1.0]], ["RadialBlur", [0.8, 24.0]], ["ChromaticAberration", [0.03]], ["Vignette", [0.7]],
            ["Flash", [0.5, 1.5, 4.0]], ["Negative", [0.4]]]:
        var good := true
        for light: float in [1.0, 0.5]:
            var values := PackedFloat32Array([1.0 / SIZE.x, 1.0 / SIZE.y, light, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0, 0.0])
            for lane in item[1].size():
                values[4 + lane] = item[1][lane]
            var now := draw(rd, "post-modules-draw-kLbPostModulesDraw*", item[0], from, places if item[0] == "RadialBlur" else buffer, depth, values.to_byte_array())
            var most := 0.0
            var changed := 0.0
            for lane in now.size():
                if lane % 4 == 0:
                    var expected := wanted(item[0], picture, offsets, depths, floori(lane / 4.0), light, item[1])
                    for channel in 4:
                        most = maxf(most, absf(now[lane + channel] - expected[channel]))
                changed = maxf(changed, absf(now[lane] - picture[lane]))
            # One that moves the picture may differ by one step of the filter (its weights have 8 bits, the noise goes to 3).
            var allowed: float = 3.0 / 256.0 if item[0] in ["Distortion", "RadialBlur", "ChromaticAberration"] else 0.002
            if now.is_empty() or most > allowed or changed < 0.1:
                print("LIBERA_DIFFERENT ", item[0], " light ", light, ": ", most, " from the formula, ", changed, " from the picture")
                good = false
        same += 1 if good else 0
    print("LIBERA_SAME ", same)
""";

    private static void Lint()
    {
        static bool Fails(string source) => PortableSource.Check(source).Count != 0;
        Require(Fails("[unroll] for(int i=0;i<4;++i) {}"), "[unroll] is engine-specific.");
        Require(Fails("float4 v=_T.SampleLevel(s,uv,0);"), "Texture methods are not portable.");
        Require(Fails("switch(k) { case 1: break; }"), "Case labels need u suffixes.");
        Require(Fails("struct S { float a, b; };"), "One struct member per declaration.");
        Require(Fails("if(any(id.xy>=r)) return;"), "Vector comparisons differ between languages.");
        Require(!Fails("// [unroll] in a comment\nswitch(k) { case 1u: break; }\nstruct S { float a; float b; };"), "Comments and portable code pass.");
        // A message says the place, and what to write instead.
        foreach (var (source, place, instead) in new[] { ("float a; /* x */ float4x4 b = mul(c, d);", "source:1:31:", "LIBERA_TRANSFORM"), ("\n  uint point = 0u;", "source:2:8:", "use another"), ("struct S { float a, b; };", "source:1:12:", "one struct member") })
            Require(PortableSource.Check(source) is [var said] && said.StartsWith(place, StringComparison.Ordinal) && said.Contains(instead, StringComparison.Ordinal), $"'{source}': {string.Join(" / ", PortableSource.Check(source))}");
    }

    /// <summary>A name of the language in a comment does nothing, and a text that is repeated can have braces (#648, finding 11).</summary>
    private static void Markers()
    {
        const string sampler = """{ "name": "T_#", "kind": "texture2D", "repeat": "pictures" }, { "name": "Out", "kind": "rwBuffer", "type": "uint" }""";
        string Generated(string source)
        {
            var path = Fixture3D(sampler);
            File.WriteAllText(Path.Combine(Path.GetDirectoryName(Path.GetDirectoryName(path)!)!, ShaderModule.CountsFile), """{ "pictures": 2 }""");
            File.WriteAllText(Path.Combine(Path.GetDirectoryName(path)!, "Module.lsl"), source);
            File.WriteAllText(path, File.ReadAllText(path).TrimEnd()[..^1] + """, "profiles": { "compute": { "inserts": { "part": "Part.lsl" }, "outputs": { "unity": { "path": "Out.compute" } } } } }""");
            File.WriteAllText(Path.Combine(Path.GetDirectoryName(path)!, "Part.lsl"), "// the inserted part\n");
            return ShaderGenerator.Generate([ShaderModule.Load(path)], BuiltInShaderBackends.CreateRegistry()).Single().Output.Content;
        }
        string Kernel(string body, string head = "") => $"{head}LIBERA_DECLARATIONS\n/*\nLIBERA_INSERT(nothing)\nLIBERA_KERNELS\n*/\nuint Kept() {{ return 7u; }}\nLIBERA_INSERT(part)\nLIBERA_KERNELS\nvoid MainMain(uint3 id)\n{{\n{body}\n}}\n";

        var braces = Generated(Kernel("    uint n = 0u;\n    LIBERA_EACH(T_#){if (id.x == #u) { n += 1#u; }}\n    LIBERA_STORE(Out, 0u, n);"));
        Require(braces.Contains("if (id.x == 0u) { n += 10u; }if (id.x == 1u) { n += 11u; }", StringComparison.Ordinal), "A repeated text can have braces of its own.");
        Require(braces.Contains("// the inserted part", StringComparison.Ordinal) && braces.Contains("LIBERA_INSERT(nothing)", StringComparison.Ordinal) && braces.Contains("return 7u", StringComparison.Ordinal), "A marker in a comment does nothing.");
        Require(Generated(Kernel("    // LIBERA_EACH(U_#){x}\n    LIBERA_STORE(Out, 0u, 1u);")).Contains("// LIBERA_EACH(U_#){x}", StringComparison.Ordinal), "A repeat in a comment stays as it is.");
        var early = Generated(Kernel("    LIBERA_STORE(Out, 0u, 1u);", "/*\nLIBERA_DECLARATIONS\n*/\nstruct First { uint a; };\n"));
        Require(early.IndexOf("struct First", StringComparison.Ordinal) is > 0 and var first && first < early.IndexOf("RWStructuredBuffer", StringComparison.Ordinal), "The place of the declarations is not in a comment.");
        foreach (var wrong in new[] { "LIBERA_EACH(T_#){a LIBERA_EACH(T_#){b}}", "LIBERA_EACH(T_#){ { a", "LIBERA_EACH(T_#) a;", "LIBERA_EACH(U_#){a}" })
            Require(Throws(() => Generated(Kernel(wrong))), $"'{wrong}' is refused.");
    }

    /// <summary>A back-end in a DLL of its own writes what the same one writes inside the program (#648, finding 15).</summary>
    private static void PluginBackends(IReadOnlyList<ShaderModule> modules)
    {
        var folder = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "liberafx-plugins-" + Guid.NewGuid().ToString("N"))).FullName;
        var (own, neighbour) = (Directory.CreateDirectory(Path.Combine(folder, "vendor")).FullName, Directory.CreateDirectory(Path.Combine(folder, "vendor-other")).FullName);
        var library = typeof(UnityShaderBackend).Assembly.Location;
        void Manifest(string assembly, string type) => File.WriteAllText(Path.Combine(own, ShaderBackendRegistry.PluginManifest), $$"""{ "assembly": "{{assembly}}", "type": "{{type}}" }""");
        foreach (var place in new[] { own, neighbour }) File.Copy(library, Path.Combine(place, Path.GetFileName(library)));
        var name = Path.GetFileName(library);

        Manifest(name, typeof(UnityShaderBackend).FullName!);
        var registry = new ShaderBackendRegistry([]);
        Require(registry.LoadPlugins(folder).SequenceEqual(["unity"]) && registry.Get("unity").GetType() != typeof(UnityShaderBackend), "The back-end comes from the DLL.");
        string[] Written(ShaderBackendRegistry from) => [.. ShaderGenerator.Generate(modules, from).SelectMany(item => item.Files).Select(file => file.Path + "\n" + file.Content)];
        var written = Written(registry);
        Require(written.Length > 10 && written.SequenceEqual(Written(new([new UnityShaderBackend()]))), "A back-end from a DLL writes the same shaders.");
        Require(Throws(() => BuiltInShaderBackends.CreateRegistry().LoadPlugins(folder)), "A back-end with the id of a built-in one is refused.");

        Manifest("../vendor-other/" + name, typeof(UnityShaderBackend).FullName!);
        Require(Throws(() => new ShaderBackendRegistry([]).LoadPlugins(folder)), "A DLL of a neighbour folder is refused, also when its name begins the same.");
        Manifest(name, typeof(BuiltInShaderBackends).FullName!);
        Require(Throws(() => new ShaderBackendRegistry([]).LoadPlugins(folder)), "A type that is no back-end is refused.");
    }

    /// <summary>Both pages of the language name everything that it has (#648, finding 12).</summary>
    private static void Documented(string root)
    {
        var words = typeof(PortableSource).GetFields(System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Static).Where(field => field.IsLiteral).Select(field => (string)field.GetRawConstantValue()!)
            .Where(word => word.StartsWith("LIBERA_", StringComparison.Ordinal)).ToArray();
        Require(words.Length > 20, "The words of the language were found.");
        foreach (var page in new[] { "docs/site/shader-language.md", "docs/site/ja/shader-language.md" })
        {
            var text = File.ReadAllText(Path.Combine(root, page));
            var missing = words.Concat(["`rows`", "`layout`", "`repeat`"]).Where(word => !Regex.IsMatch(text, Regex.Escape(word) + (word[0] == '`' ? "" : @"\b"))).ToArray();
            Require(missing.Length == 0, $"{page} does not name {string.Join(", ", missing)}.");
        }
    }

    private static void Expansion()
    {
        var expanded = PortableSource.ExpandCalls("x=F(a,F(b,c)),y=F( (1,2) , g(3) );", "F", arguments => "[" + string.Join("|", arguments) + "]");
        Require(expanded == "x=[a|[b|c]],y=[(1,2)|g(3)];", $"Calls expand with balanced arguments: {expanded}");
        var renamed = PortableSource.ReplaceIdentifiers("float2 lerp2 = lerp(a,b,t); // lerp", new Dictionary<string, string> { ["lerp"] = "mix" });
        Require(renamed == "float2 lerp2 = mix(a,b,t); // lerp", "Identifiers are replaced whole, outside comments.");
    }

    private static void Registry()
    {
        var registry = BuiltInShaderBackends.CreateRegistry();
        Require(registry.Backends.Select(item => item.Id).SequenceEqual(["unreal", "unity", "godot"]), "Built-in backends ship with the SDK.");
        Require(Throws(() => registry.Add(new FakeBackend("unity", ShaderSdk.ApiVersion))), "Backend ids are unique.");
        Require(Throws(() => registry.Add(new FakeBackend("vendor.engine", ShaderSdk.ApiVersion + 1))), "Backends built for another SDK API are refused.");
        registry.Add(new FakeBackend("vendor.engine", ShaderSdk.ApiVersion));
        Require(registry.Get("vendor.engine").Name == "Fake", "External backends use the same contract.");
    }

    private static void CompileHlsl(IReadOnlyList<GeneratedShader> shaders)
    {
        // CI sets LIBERAFX_REQUIRE_DXC=1: there a missing compiler, or one without HLSL 2021, fails the suite
        // instead of skipping the checks. Local runs without DXC report a skip.
        var required = Environment.GetEnvironmentVariable("LIBERAFX_REQUIRE_DXC") == "1";
        var dxc = Environment.GetEnvironmentVariable("LIBERAFX_DXC");
        // The newest Windows Kit DXC: it also takes -HV 2021, the HLSL version Unreal SM6 compiles.
        var kits = @"C:\Program Files (x86)\Windows Kits\10\bin";
        if (string.IsNullOrEmpty(dxc) && Directory.Exists(kits))
            dxc = Directory.EnumerateDirectories(kits, "10.*")
                .Select(kit => (Version: Version.TryParse(Path.GetFileName(kit), out var version) ? version : new Version(), Path: Path.Combine(kit, "x64", "dxc.exe")))
                .Where(kit => File.Exists(kit.Path)).OrderByDescending(kit => kit.Version).Select(kit => kit.Path).FirstOrDefault() ?? "";
        if (!File.Exists(dxc))
        {
            Require(!required, "DXC not found, but LIBERAFX_REQUIRE_DXC=1 requires the HLSL compile checks (install a Windows Kit or set LIBERAFX_DXC).");
            TestEnvironment.Skip("tool:dxc", "DXC not found (install a Windows Kit or set LIBERAFX_DXC); no HLSL output was compiled.");
            return;
        }
        Console.WriteLine("DXC: " + dxc);
        var versions = new List<string> { "2018" };
        {
            var help = new ProcessStartInfo(dxc, "-help") { RedirectStandardOutput = true, RedirectStandardError = true };
            using var process = Process.Start(help)!;
            var text = process.StandardOutput.ReadToEnd();
            process.WaitForExit();
            if (text.Contains("2021", StringComparison.Ordinal)) versions.Add("2021");
            else
            {
                Require(!required, $"{dxc} has no HLSL 2021, but LIBERAFX_REQUIRE_DXC=1 requires the Unreal SM6 language check.");
                TestEnvironment.Skip("tool:dxc-2021", "DXC without HLSL 2021: the Unreal SM6 language version is not checked.");
            }
        }
        var folder = Path.Combine(Path.GetTempPath(), "libera-shader-sdk-" + Environment.ProcessId);
        Directory.CreateDirectory(folder);
        try
        {
            const string materialEntry = """

ParticleMaterialValues MakeParticle()
{
    ParticleMaterialValues particle;
    particle.standard=float4(0,0,0,0); particle.color=particle.standard; particle.custom0=particle.standard;
    particle.custom1=particle.standard; particle.custom2=particle.standard; particle.custom3=particle.standard; particle.index=0.0;
    particle.spriteCurrent=particle.standard; particle.spriteNext=particle.standard; particle.spriteTime=particle.standard;
    particle.view=float4(65504.0,65504.0,0,0); particle.normal=float3(0,0,1); particle.toward=particle.normal;
    particle.axisX=float3(1,0,0); particle.axisY=float3(0,1,0); particle.axisZ=float3(0,0,1); particle.acrossX=particle.axisX; particle.acrossY=particle.axisY;
    particle.cameraX=particle.axisX; particle.cameraY=particle.axisY; particle.cameraZ=particle.axisZ;
    particle.lodFade=float4(0,0,0,0); return particle;
}
""";
            // The engine's view is outside the modules (#284 reads its exposure): a stand-in for Unreal's.
            const string unrealView = "struct EngineView { float PreExposure; }; EngineView ResolvedView;\n";
            var compiles = new List<(string Backend, string Variant, string Source, string Entry, string Profile, string Version)>();
            foreach (var shader in shaders.Where(item => item.Backend.Id is "unreal" or "unity"))
            {
                // Unreal's Platform.ush only exists inside the engine. The content alone: Unity's second file of the GPU particles has the same text (#577).
                var text = shader.Output.Content.Replace("#include \"/Engine/Public/Platform.ush\"\n", "", StringComparison.Ordinal);
                // Generated Unreal libraries included by other modules (World Field in Fluid 3D, the
                // Fluid 2D shading in its surface pass): inline them.
                if (shader.Backend.Id == "unreal")
                    text = Regex.Replace(text, @"#include ""/LiberaGpu/Private/(\w+\.ush)""\n", match =>
                        shaders.SingleOrDefault(item => item.Backend.Id == "unreal" && item.Output.Path == "Shaders/Private/" + match.Groups[1].Value)?.AllText()
                            .Replace("#include \"/Engine/Public/Platform.ush\"\n", "", StringComparison.Ordinal) + "\n" ?? match.Value);
                var variants = new List<(string Name, string Text, string Entry, string Profile)>();
                if (shader.Profile == ShaderProfiles.Raster)
                {
                    // Unity: the HLSLPROGRAM block of each ShaderLab pass, without its pragmas.
                    var blocks = Regex.Matches(text, @"HLSLPROGRAM\n(.*?)ENDHLSL", RegexOptions.Singleline).Select(match => match.Groups[1].Value).ToArray();
                    foreach (var pass in shader.Module.Passes.Where(item => item.IsFor(shader.Backend.Id)))
                    {
                        var body = shader.Backend.Id == "unity"
                            ? Regex.Replace(blocks.Single(block => Regex.IsMatch(block, $@"#pragma vertex {pass.Name}VS\s")), @"(?m)^\s*#pragma.*\n", "")
                            : text;
                        variants.Add(($"raster-{pass.Name}-vs", body, pass.Name + "VS", "vs_6_0"));
                        variants.Add(($"raster-{pass.Name}-ps", body, pass.Name + "PS", "ps_6_0"));
                        // Unity's render target sprites: the GPU particle keyword variant too.
                        if (shader.Backend.Id == "unity" && body.Contains("LIBERA_GPU_SPRITE", StringComparison.Ordinal))
                            variants.Add(($"raster-{pass.Name}-ps-gpu", "#define LIBERA_GPU_SPRITE 1\n" + body, pass.Name + "PS", "ps_6_0"));
                    }
                }
                else if (shader.Module.Id == "world-field")
                {
                    // W6-1: the interpreter's World Field library, called from a compute entry like op 54.
                    const string entry = "RWStructuredBuffer<float4> Out;\n[numthreads(64,1,1)] void Main(uint3 id : SV_DispatchThreadID)" +
                        " { Out[id.x] = LiberaWorldFieldRead(id.x & 3u, id.x >> 2u, float3(id)); }\n";
                    variants.Add(("world-field", text + entry, "Main", "cs_6_0"));
                }
                else if (shader.Profile == ShaderProfiles.Compute)
                {
                    // Every kernel of the module (Procedural: Generate; GpuTopology: Trail, Build, Args).
                    var kernelSource = Regex.Replace(text, @"(?m)^#pragma kernel \w+\n", "");
                    foreach (var kernel in shader.Module.Kernels)
                        variants.Add(($"compute-{kernel.Name}", kernelSource, kernel.Name, "cs_6_0"));
                }
                else if (shader.Module.Id == "particle-sprite")
                {
                    const string reader = "StructuredBuffer<float4> Sprite;\nfloat4 LiberaSpriteRead(uint index) { return Sprite[index]; }\n";
                    const string entry = "float4 Main(uint vertexId : SV_VertexID, float age : TEXCOORD0) : SV_Position { float4 cell; float2 offset, scale; float angle;" +
                        " LiberaSpriteSample(vertexId / 6u, age, cell, offset, scale, angle); float2 corner = LiberaParticleCorner(float2(1, -1), float2(2, 1), age, true, offset, scale, angle);" +
                        " return float4(corner + LiberaParticleSpriteUv(corner, cell), 0, 1); }\n";
                    variants.Add(("material", reader + text + entry, "Main", "vs_6_0"));
                }
                else if (shader.Module.Id == "sprite-material")
                {
                    const string entry = "float4 Main(float2 uv : TEXCOORD0, float4 a : TEXCOORD1, float4 b : TEXCOORD2) : SV_Target { float2 uvA, uvB; float blend;" +
                        " LiberaFlipbookUV(uv, LiberaFlipbookRect(a), b, a.x, uvA, uvB, blend); return LiberaFlipbookMix(float4(uvA, 0, 1), float4(uvB, 0, 1), blend); }\n";
                    variants.Add(("material", text + entry, "Main", "ps_6_0"));
                }
                else if (shader.Module.Id == "vertex-animation")
                {
                    // #351, #574: the whole vertex step. Unreal passes its texture in, Unity's glue reads its buffer in a function of its own.
                    const string reader = "Texture2D<float4> Animation;\nfloat4 LiberaMovementTexel(int2 at) { return Animation.Load(int3(at, 0)); }\n";
                    var entry = "float4 Main(float3 position : POSITION, float3 normal : NORMAL, float2 column : TEXCOORD1, float4 shape : TEXCOORD2, float place : TEXCOORD3) : SV_Position {" +
                        " LiberaVertexAnimationMove(place, column, shape, 0, 1, position, normal" + (shader.Backend.Id == "unreal" ? ", Animation" : "") + "); return float4(position + normal, 1); }\n";
                    variants.Add(("material", reader + text + entry, "Main", "vs_6_0"));
                }
                else if (shader.Module.Id == "exposure")
                {
                    const string entry = "float4 Main(float3 light : TEXCOORD0) : SV_Target { return float4(LiberaExposure(light, 0.5), 1); }\n";
                    variants.Add(("material", (shader.Backend.Id == "unreal" ? unrealView : "") + text + entry, "Main", "ps_6_0"));
                }
                else if (shader.Module.Id == "post-modules")
                {
                    // #526: every module of the screen. What reads the picture is the engine's: a stand-in for it.
                    const string entry = "float4 Main(float2 uv : TEXCOORD0) : SV_Target { return LiberaPostDistortion(uv, LiberaPostDistortionFrom(uv, float2(0.01, 0)), 0, 0.5) + LiberaPostRadialBlurAlong(uv, uv * 1000, float4(0.1, 0.1, 2, 1), 1, 24, float3(1, 0, 1)) +" +
                        " LiberaPostChromaticAberration(uv, 0.01) + LiberaPostNegative(uv, 1, 1) + LiberaPostVignette(uv, 1) + LiberaPostFlash(uv, float3(1, 1, 1), 1); }\n";
                    var engine = shader.Backend.Id == "unity"
                        ? "Texture2D _BlitTexture; SamplerState sampler_LinearClamp;\n#define LIBERA_SCENE_DEPTH(uv) _BlitTexture.SampleLevel(sampler_LinearClamp, uv, 0).x\n#define SAMPLE_TEXTURE2D_X_LOD(name, s, uv, level) name.SampleLevel(s, uv, level)\n"
                        : "Texture2D Screen0; SamplerState Clamp0;\n#define PPI_PostProcessInput0 14\n#define PPI_SceneDepth 1\n#define LIBERA_SCENE_DEPTH 1\nfloat2 ViewportUVToSceneTextureUV(float2 uv, uint id) { return uv; }\n" +
                            "float2 ClampSceneTextureUV(float2 uv, uint id) { return uv; }\nfloat4 SceneTextureLookup(float2 uv, int id, bool filtered) { return Screen0.SampleLevel(Clamp0, uv, 0); }\n";
                    variants.Add(("material", engine + text + entry, "Main", "ps_6_0"));
                }
                else if (shader.Module.Id == "distortion")
                {
                    // The Distortion Renderer's per-fragment offset, once for the ring and once for a normal map.
                    const string entry = "float2 Main(float2 uv : TEXCOORD0, float4 axes : TEXCOORD1, float2 rg : TEXCOORD2) : SV_Target" +
                        " { return LiberaDistortionOffset(uv, axes.xy, axes.zw, rg, false, 0.03, 1.0, 0.65, 0.25) +" +
                        " LiberaDistortionOffset(uv, axes.xy, axes.zw, rg, true, 0.03, 0.5, 0.65, 0.25); }\n";
                    variants.Add(("material", text + entry, "Main", "ps_6_0"));
                }
                else if (shader.Module.Id == "fluid-2d-shading")
                {
                    const string entry = "float4 Main(float3 n : TEXCOORD0) : SV_Target { float2 s = LiberaFluid2DSlope(0.0, 1.0, 0.0, 1.0, float2(0.01, 0.01), float2(1.0, 1.0));" +
                        " return LiberaFluid2DShade(float4(1, 1, 1, 1), float4(s, 0, 0), 1u, 0.5, normalize(n), float3(0, 0, 1), float3(0, 1, 0)); }\n";
                    variants.Add(("material", text + entry, "Main", "ps_6_0"));
                }
                else if (shader.Module.Id == "gpu-topology-strip")
                {
                    const string entry = "float4 Main(uint id : SV_VertexID) : SV_Position { LiberaTopologyCorner corner = LiberaTopologyCornerAt(id, float3(0, 0, 0));" +
                        " return float4(corner.position + corner.normal + float3(corner.uv, corner.along), corner.color.a + float(corner.segment) + float(corner.valid)); }\n";
                    variants.Add(("material", text + entry, "Main", "vs_6_0"));
                }
                else if (shader.Module.Id == "water-fade")
                {
                    // #470: Unity's file also reads the picture of the water, with the camera's constant that the engine declares.
                    var unity = shader.Backend.Id == "unity";
                    var entry = "float4 Main(float2 water : TEXCOORD0, float3 view : TEXCOORD1) : SV_Target { return LiberaWaterFade(water, view.z, 1.0, 0.01)" +
                        (unity ? " * LiberaWaterRead(water, view, 1.0)" : "") + "; }\n";
                    variants.Add(("material", (unity ? "float4 unity_OrthoParams;\n" : "") + text + entry, "Main", "ps_6_0"));
                }
                else if (shader.Backend.Id == "unity")
                {
                    variants.Add(("material", text + materialEntry + "float4 Main(float2 uv : TEXCOORD0) : SV_Target { return EvaluatePixel(uv,MakeParticle()); }\n", "Main", "ps_6_0"));
                }
                else
                {
                    const string call = "float4 Main(float2 uv : TEXCOORD0) : SV_Target { PixelProgramContext c=(PixelProgramContext)0; return EvaluatePixel(uv,MakeParticle(),c,P LIBERA_PIXEL_TEXTURES(T),T_0,S)+EvaluatePixel(uv,MakeParticle(),c,P LIBERA_PIXEL_TEXTURES(T),S); }\n";
                    const string globals = "Texture2D P; LIBERA_DECLARE_PIXEL_TEXTURES(T) SamplerState S;\n";
                    variants.Add(("material", "#define LIBERA_GPU_PARTICLE_CUSTOM 0\n" + unrealView + text + materialEntry + globals + call, "Main", "ps_6_0"));
                    variants.Add(("material-gpu", "#define LIBERA_GPU_PARTICLE_CUSTOM 1\n" + unrealView + text + materialEntry + globals + call, "Main", "ps_6_0"));
                }
                // The large form of a material (PixelInterpreter.lsl) compiles too.
                if (text.Contains("LIBERA_PIXEL_LARGE", StringComparison.Ordinal))
                    variants.AddRange(variants.Where(item => item.Item4 == "ps_6_0").Select(item => (item.Item1 + "-large", "#define LIBERA_PIXEL_LARGE 1\n" + item.Item2, item.Item3, item.Item4)).ToArray());
                foreach (var (variant, source, entry, profile) in variants)
                foreach (var version in versions)
                    compiles.Add((shader.Backend.Id, variant, source, entry, profile, version));
            }
            // Every compile has its own file, so they run in parallel (DXC is single-threaded per file).
            var unityInclude = Path.Combine(RepositoryRoot(), "Plugins", "Unity", "Runtime", "Resources");
            var failures = new System.Collections.Concurrent.ConcurrentBag<(int Index, string Message)>();
            Parallel.For(0, compiles.Count, new ParallelOptions { MaxDegreeOfParallelism = Math.Max(1, Environment.ProcessorCount / 2) }, index =>
            {
                var (backend, variant, source, entry, profile, version) = compiles[index];
                var path = Path.Combine(folder, $"{index:D4}-{backend}-{variant}.hlsl");
                File.WriteAllText(path, source);
                var start = new ProcessStartInfo(dxc) { RedirectStandardError = true, RedirectStandardOutput = true };
                foreach (var argument in new[] { "-nologo", "-HV", version, "-T", profile, "-E", entry, "-Fo", path + ".cso", path }) start.ArgumentList.Add(argument);
                // Unity outputs may include the package's hand-written headers (particle custom data, pixel interpreter).
                if (backend == "unity")
                    foreach (var argument in new[] { "-I", unityInclude }) start.ArgumentList.Add(argument);
                using var process = Process.Start(start)!;
                var errorsTask = process.StandardError.ReadToEndAsync();
                var output = process.StandardOutput.ReadToEnd();
                process.WaitForExit();
                if (process.ExitCode != 0)
                    failures.Add((index, $"DXC (HLSL {version}) compiles {backend}/{variant}:\n{errorsTask.Result}{output}"));
            });
            // The first failure in the serial order, so the message is the same on every run.
            if (!failures.IsEmpty) Require(false, failures.OrderBy(failure => failure.Index).First().Message);
            Console.WriteLine($"DXC compiled every HLSL output ({compiles.Count} compiles).");
            var fxc = Path.Combine(Path.GetDirectoryName(dxc)!, "fxc.exe");
            if (File.Exists(fxc))
            {
                var material = shaders.Single(item => item.Backend.Id == "unreal" && item.Profile == ShaderProfiles.Material && item.Module.Id == "procedural");
                VerifyWordsKeepTheirBits(fxc, folder, unrealView, material.AllText());
            }
            else
            {
                Require(!required, "FXC not found beside DXC, but LIBERAFX_REQUIRE_DXC=1 requires the SM5 check.");
                TestEnvironment.Skip("tool:fxc", "FXC not found beside DXC: the SM5 code of Unreal's material is not checked.");
            }
        }
        finally
        {
            Directory.Delete(folder, recursive: true);
        }
    }

    /// <summary>#538: a GPU particle's attributes reach Unreal's material as raw bits in a float4. The SM5 compiler picks a lane of a float4 with
    /// a dot product, which loses the bits of an int, a uint and a bool. The engine tests run on SM6, so this looks at the compiled SM5 code.</summary>
    private static void VerifyWordsKeepTheirBits(string fxc, string folder, string view, string text)
    {
        var path = Path.Combine(folder, "unreal-material-words.hlsl");
        // The read is a macro that names the caller's program, textures and sampler.
        var textures = Regex.Match(text, @"#define LIBERA_PARTICLE_CUSTOM_READ\(particle,channel,kind\) ParticleMaterialCustom\(([^)]*)\)").Groups[1].Value
            .Split(',').Where(name => name == "program" || name.Contains("exture", StringComparison.Ordinal));
        // The engine's instance data is outside the module: a stand-in for it. Only the read of a word is left in the compiled code.
        File.WriteAllText(path, "#define LIBERA_INSTANCE_WORDS 1\n#define VF_USE_PRIMITIVE_SCENE_DATA 1\n#define SHADER_USES_PRIMITIVE_UBO 0\n" +
            "StructuredBuffer<float4> Payload; float4 LoadInstancePayloadDataElement(uint index) { return Payload[index]; }\n" + view +
            text.Replace("#include \"/Engine/Public/Platform.ush\"\n", "", StringComparison.Ordinal) +
            "\nuint Channel; uint Kind; ParticleMaterialValues Particle; PixelProgramContext context; Texture2D " + string.Join(", ", textures) +
            "; SamplerState linearSampler;\nfloat4 Main() : SV_Target { ParticleMaterialValues particle = Particle; particle.wordCount = 32u;" +
            " return LIBERA_PARTICLE_CUSTOM_READ(particle, Channel, Kind); }\n");
        var start = new ProcessStartInfo(fxc) { RedirectStandardError = true, RedirectStandardOutput = true };
        foreach (var argument in new[] { "/nologo", "/T", "ps_5_0", "/E", "Main", "/Fc", path + ".asm", path }) start.ArgumentList.Add(argument);
        using var process = Process.Start(start)!;
        var errorsTask = process.StandardError.ReadToEndAsync();
        var output = process.StandardOutput.ReadToEnd();
        process.WaitForExit();
        Require(process.ExitCode == 0, $"FXC compiles the read of a particle's word:\n{errorsTask.Result}{output}");
        var code = File.ReadAllText(path + ".asm");
        Require(code.Contains("ld_structured", StringComparison.Ordinal) && !Regex.IsMatch(code, @"^\s*dp4 ", RegexOptions.Multiline),
            "SM5 reads a particle's word without a dot product, which would lose the bits of an int, a uint and a bool.");
        Console.WriteLine("FXC: Unreal's material keeps the bits of a particle's words.");
    }

    private static int Compatibility(string root)
    {
        using var document = System.Text.Json.JsonDocument.Parse(File.ReadAllText(Path.Combine(root, "SDK/compatibility.json")));
        return document.RootElement.GetProperty("shaderAbi").GetInt32();
    }

    private static string RepositoryRoot()
    {
        // The working directory first: the suite runner starts the built test binary from the repository root.
        foreach (var start in new[] { Environment.CurrentDirectory, AppContext.BaseDirectory })
            for (var directory = new DirectoryInfo(start); directory is not null; directory = directory.Parent)
                if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        throw new DirectoryNotFoundException("LiberaFx.slnx was not found above the working directory or the test output.");
    }

    // A one-resource compute module in a temporary folder (for declaration errors).
    private static string Fixture3D(string resource)
    {
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-sdk-" + Guid.NewGuid().ToString("N"), "Module");
        Directory.CreateDirectory(directory);
        File.WriteAllText(Path.Combine(directory, "Module.lsl"), "LIBERA_DECLARATIONS\nLIBERA_KERNELS\nvoid MainMain(uint3 id)\n{\n}\n");
        var path = Path.Combine(directory, "Module.shader.json");
        File.WriteAllText(path, "{ \"schemaVersion\": 1, \"id\": \"fixture\", \"prefix\": \"Fixture\", \"source\": \"Module.lsl\", \"resources\": [ " + resource +
            " ], \"kernels\": [ { \"name\": \"Main\", \"threads\": [1, 1, 1] } ] }");
        return path;
    }

    private static bool Throws(Action action)
    {
        try { action(); return false; }
        catch (InvalidDataException) { return true; }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private sealed class FakeBackend(string id, int apiVersion) : IShaderBackend
    {
        public string Id => id;
        public string Name => "Fake";
        public int ApiVersion => apiVersion;
        public IReadOnlySet<string> Profiles { get; } = new HashSet<string> { ShaderProfiles.Compute };
        public string PluginRoot => "fake";
        public ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context) => new("x", "", []);
    }
}
