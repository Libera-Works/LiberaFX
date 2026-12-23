using System.Buffers.Binary;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// Morph colours (#102, docs/design/morph-colors.md): Point Texture in Point Attributes (procedural and engine textures),
// Source Color recorded like Home, and Arrive Color = lerp(Source Color, Target Color, saturate(Progress)) on CPU and GPU.
// The CPU runtime runs through the C ABI the engines use; the GPU side is the lowered kernel evaluated with the
// values of Core's nodes (#291), compared with the CPU colours particle by particle.
public static class MorphColorTests
{
    /// <summary>The Engine Texture identity of the test fixtures (each engine binds it to a 2 x 2 texture).</summary>
    public const string TextureIdentity = "LogoTexture";
    private const int FirstCustomCountOffset = 8 + 16 + 4 + 4 + 4 + 8 + 4 + 8 + 16 + 4;
    private static readonly float[] Blue = [0, 0, 1, 1];

    public static void Run()
    {
        VerifySamplesCompile();
        VerifyPointTextureErrors();
        VerifyProceduralPointTexture();
        VerifyGpuLowering();
        VerifyCpuRuntimeAndParity();
        Console.WriteLine("Morph colour checks passed.");
    }

    // The sample and its GPU form compile; the CPU one stores Target 3 + Target Color 4 + Home 3 + Source Color 4 custom channels.
    private static void VerifySamplesCompile()
    {
        foreach (var (name, graph) in new[] { ("CpuLogoMorph", ParticleSamples.Create("CpuLogoMorph")), ("GPU logo morph", GpuLogoMorph()) })
        {
            var table = PointSetTable.Extract(graph);
            foreach (var set in new[] { ParticleSamples.LogoFromPointSet, ParticleSamples.LogoToPointSet })
                Require(table.Find(set) is { AttributeRule.Length: > 16, Weighting: { Attribute: 5, Lane: 3 } },
                    $"{name}: {set} carries its Point Texture rule and the alpha weight.");
            SpawnableGroupPackage.Compile(graph);
        }
        var payload = SpawnableGroupPackage.Compile(ParticleSamples.Create("CpuLogoMorph")).CpuPrograms;
        Require(BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(FirstCustomCountOffset)) == 14,
            "Target, Target Color, Home and Source Color take 3 + 4 + 3 + 4 custom channels.");
        // Arrive's Color output unused: no Source Color channel.
        var plain = ParticleGoalTests.ArriveGraph();
        Require(BinaryPrimitives.ReadUInt32LittleEndian(SpawnableGroupPackage.Compile(plain).CpuPrograms.AsSpan(FirstCustomCountOffset)) == 6,
            "Without Arrive Color nothing more is stored.");
    }

    private static GraphSnapshot GpuLogoMorph() => ParticleSamples.Place(MorphFixtures.GpuLogoMorph(), "GpuLogoMorph");

    // A Point Texture needs exactly one source.
    private static void VerifyPointTextureErrors()
    {
        var graph = ParticleSamples.LogoMorph(TextureIdentity);
        Reject(EditPointTexture(graph, ParticleSamples.LogoFromPointSet, node => node with
        {
            Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != "texture")]
        }), "needs a texture");
        // Both sources: give logo B's Point Texture an engine identity next to its Procedural Texture.
        Reject(EditPointTexture(graph, ParticleSamples.LogoToPointSet, node => node with
        {
            Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != "texture"), new("texture", "string", JsonSerializer.SerializeToElement("Other"))]
        }), "has both a Procedural Texture and an engine texture");
    }

    // The editor preview runs the rule as Core does: logo A's colour at exact UVs (no rasterization).
    private static void VerifyProceduralPointTexture()
    {
        var rule = PointSetTable.Extract(ParticleSamples.Create("CpuLogoMorph")).Find(ParticleSamples.LogoFromPointSet)!.AttributeRule!;
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var preview = Marshal.GetDelegateForFunctionPointer<AttributesPreview>(NativeLibrary.GetExport(library, "libera_point_set_attributes_preview"));
        (float U, float V)[] uvs = [(.8f, .5f), (.5f, .5f), (.5f, .2f), (.2f, .5f), (1.4f, .5f)];
        var vertices = new float[uvs.Length * 18];
        for (var i = 0; i < uvs.Length; i++)
        {
            vertices[i * 18 + 10] = uvs[i].U;
            vertices[i * 18 + 11] = uvs[i].V;
        }
        var colors = new float[uvs.Length * 4];
        Require(preview(rule, (uint)rule.Length, vertices, (uint)uvs.Length, colors) == 0, "The preview runs the logo rule.");
        float Smooth(float lo, float hi, float x) { var t = Math.Clamp((x - lo) / (hi - lo), 0, 1); return t * t * (3 - 2 * t); }
        for (var i = 0; i < uvs.Length; i++)
        {
            // Clamp address: U 1.4 reads the edge (U 1).
            var (u, v) = (Math.Clamp(uvs[i].U, 0, 1), uvs[i].V);
            var ring = 1 - Smooth(.06f, .09f, Math.Abs(MathF.Sqrt((u - .5f) * (u - .5f) + (v - .5f) * (v - .5f)) - .3f));
            var t = Smooth(0, 1, u);
            float[] expected = [.1f + .1f * t, .3f + .7f * t, 1 - .1f * t, ring];
            for (var lane = 0; lane < 4; lane++)
                Require(Math.Abs(colors[i * 4 + lane] - expected[lane]) < 1e-5,
                    $"UV ({uvs[i].U}, {uvs[i].V}) lane {lane}: {colors[i * 4 + lane]} (expected {expected[lane]}).");
        }
        Require(colors[3] > .99f && colors[7] < 1e-6f, "The ring is opaque on its line and transparent in its centre.");
        // An Engine Texture reads zeros in the editor preview.
        var engineRule = PointSetTable.Extract(ParticleSamples.LogoMorph(TextureIdentity)).Find(ParticleSamples.LogoFromPointSet)!.AttributeRule!;
        Require(preview(engineRule, (uint)engineRule.Length, vertices, (uint)uvs.Length, colors) == 0 && colors.All(value => value == 0),
            "An Engine Texture reads (0, 0, 0, 0) until an engine sends it.");
    }

    // GPU: Source Color is recorded from the Spawn colour, Arrive Color lowers to existing opcodes and its lowered math
    // is lerp(start, target, saturate(eased progress)), clamped for overshooting easings.
    private static void VerifyGpuLowering()
    {
        var program = GpuProgram(GpuLogoMorph());
        var compiled = GpuParticleEditorService.Compile(new GpuEditorState { Program = program });
        foreach (var kernel in compiled.RegisterKernels)
            Require(kernel.Instructions.All(instruction => (uint)instruction.Opcode < 60u), $"Kernel {kernel.KernelId} uses only existing opcodes.");
        var lowered = GpuGoalLowering.Lower(program);
        var spawn = lowered.Kernels.Single(kernel => kernel.Stage == KernelStage.Spawn);
        Require(spawn.Writes.Single(write => write.Attribute == GpuGoalLowering.SourceColorAttribute).Value ==
                spawn.Writes.Single(write => write.Attribute == "Color").Value, "Source Color records the Spawn colour.");
        var update = lowered.Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
        Require(!lowered.Kernels.SelectMany(kernel => kernel.Nodes).Any(node => GpuGoalLowering.IsGoalOp(node.Op)), "Arrive Color is lowered.");
        float[] target = [1, .3f, .4f, .5f];
        foreach (var age in new[] { 0f, .5f, 1.25f, 2.5f, 4f })
        {
            var color = GpuColor(update, Blue, target, age);
            var p = Math.Clamp(CoreValues.Ease(age / (float)ParticleSamples.LogoArrivalSeconds, 9), 0, 1);
            for (var lane = 0; lane < 4; lane++)
                Require(Math.Abs(color[lane] - (Blue[lane] + (target[lane] - Blue[lane]) * p)) < 1e-6, $"GPU Arrive Color at age {age}, lane {lane}.");
        }
        // In-out Back easing (24) overshoots position but not colour.
        var back = GpuDsl.Compile("@Color = arriveColor(@SourceColor, @TargetColor, @Age, 1, 24);", "update", KernelStage.Update,
            options: new DslLoweringOptions { AttributeDeclarations = program.Attributes });
        var backKernel = GpuGoalLowering.Lower(program with { Kernels = [program.Kernels[0], back] }).Kernels[1];
        for (var age = 0f; age <= 1.2f; age += .05f)
            Require(GpuColor(backKernel, Blue, target, age).Select((value, lane) => (value, lane)).All(item =>
                item.value >= Math.Min(Blue[item.lane], target[item.lane]) - 1e-6 && item.value <= Math.Max(Blue[item.lane], target[item.lane]) + 1e-6),
                $"An overshooting easing keeps the colour between the two ends (age {age}).");
    }

    // The CPU runtime through the C ABI: Engine Texture identities, a texture arriving after load, the weighted pick
    // following it, Arrive Color on every particle, and the lowered GPU math giving the same colour at the same age.
    private static void VerifyCpuRuntimeAndParity()
    {
        var graph = ParticleSamples.LogoMorph(TextureIdentity, rate: 400, burst: 0);
        var gpuUpdate = GpuGoalLowering.Lower(GpuProgram(GpuLogoMorph())).Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var timing = Export<Timing>("libera_spawnable_host_scoped_cpu_particle_timing");
        var identities = Export<Identities>("libera_spawnable_host_point_set_texture_identities");
        var setTexture = Export<SetTexture>("libera_spawnable_host_set_point_set_texture");
        var id = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToByteArray(true);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        var time = 0.0;
        const double step = 1.0 / 60;
        void Run(double seconds) { for (var end = time + seconds - 1e-9; time < end;) { time += step; Check(advance(host, time, step)); } }
        List<(double[] Position, double[] Color, double Age)> Read()
        {
            Check(count(host, id, out var alive));
            var result = new List<(double[], double[], double)>();
            for (uint index = 0; index < alive; index++)
            {
                Check(particle(host, id, index, memory));
                double Lane(int offset) => CpuParticleSnapshotLayout.Lane(memory, (offset - 8) / 8);
                Check(timing(host, new byte[16], 0, id, index, out var age, out _));
                result.Add(([Lane(8), Lane(16), Lane(24)], [Lane(32), Lane(40), Lane(48), Lane(56)], age));
            }
            return result;
        }
        try
        {
            Require(identities(host, null, 0, out var size, out var listed) == 4 /* insufficient work: the size */, "The identity query reports its size.");
            var buffer = new byte[size];
            Check(identities(host, buffer, size, out _, out _));
            Require(listed == 1 && Encoding.UTF8.GetString(buffer).TrimEnd('\0') == TextureIdentity, "The host lists the Engine Texture the rule reads.");
            Require(setTexture(host, TextureIdentity, 4096, 1, new byte[4096 * 4], 0) != 0, "A texture over 2048 a side is refused.");

            // Not sent yet: logo A reads (0, 0, 0, 0), so all its weights are 0 and it picks unweighted (the Point Set
            // Weight rule); the particles start from colour 0, so their alpha is the progress.
            Run(.25);
            var early = Read();
            Require(early.Count > 50 && early.All(item => item.Color[3] < .05), $"Before the texture arrives the source colour is 0 ({early.Count}).");

            // An opaque blue texture arrives: the set is coloured again and particles are born blue, then blend into logo B.
            Check(setTexture(host, TextureIdentity, 2, 2, [0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255], 1));
            Run(3);
            // Only particles born after the texture arrived (the early ones are 3 s old or more).
            var particles = Read().Where(item => item.Age < 3 - 1e-6).ToList();
            Require(particles.Count > 500, $"Particles are born once the texture arrives ({particles.Count}).");
            var arrived = 0;
            foreach (var (position, color, age) in particles)
            {
                // Logo B's palette has red 1, so red is the progress (blue's red is 0).
                var progress = color[0];
                var candidates = new[] { age, age - step }.Select(a => Math.Clamp(CoreValues.Ease((float)(a / ParticleSamples.LogoArrivalSeconds), 9), 0, 1)).ToArray();
                Require(candidates.Any(p => Math.Abs(p - progress) < 1e-4), $"CPU colour follows the eased progress (red {progress}, age {age}).");
                if (progress < .05) continue;
                // The target colour this particle carries, recovered from the blend, lies on logo B's palette.
                // Logo B's alpha is below 1 at its edge (a surface pick blends the corners), its red always 1.
                double[] target = [1, color[1] / progress, (color[2] - (1 - progress)) / progress, (color[3] - (1 - progress)) / progress];
                Require(target[1] is > .09 and < .46 && target[2] is > .09 and < .61 && target[3] is > -1e-3 and < 1.001,
                    $"Target Color is logo B's ({string.Join(", ", target)}).");
                // GPU: the lowered Arrive Color at the same age gives the same colour.
                var gpu = new[] { age, age - step }.Select(a => GpuColor(gpuUpdate, Blue, [.. target.Select(value => (float)value)], (float)a));
                Require(gpu.Any(c => c.Select((value, lane) => Math.Abs(value - color[lane])).Max() < 2e-4),
                    $"The GPU Arrive Color matches the CPU colour (age {age}).");
                if (age >= ParticleSamples.LogoArrivalSeconds)
                {
                    ++arrived;
                    var radius = Math.Sqrt(position[0] * position[0] + position[1] * position[1]);
                    Require(radius < .375 * 3 && Math.Abs(position[2]) < 1e-6, $"An arrived particle lies on logo B's disc ({radius}).");
                }
            }
            Require(arrived > 100, $"Particles arrive on logo B ({arrived}).");

            // A texture opaque only on its right half (texels in column 1): the weighted pick follows it at once.
            Check(setTexture(host, TextureIdentity, 2, 2, [255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 255, 0, 255, 255, 255, 255], 0));
            Run(.5);
            var young = Read().Where(item => item.Age < .1).ToList();
            // The texture is read bilinearly (texel centres at u = 0.25 and 0.75), so points just left of the middle still
            // have some weight: nearly all, not all, new particles are on the right half (#213 changed which ones are drawn).
            var right = young.Count(item => item.Position[0] > -1e-3);
            Require(young.Count > 10 && right >= young.Count * 9 / 10 && young.All(item => item.Color[2] > .99),
                $"After the texture changes, new particles are born on its opaque half with its colour ({right} of {young.Count}).");
        }
        finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
    }

    /// <summary>Engine fixtures (docs/design/morph-colors.md §5): `--morph-color-fixtures &lt;new dir&gt;`.</summary>
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new fixture directory.");
        Directory.CreateDirectory(directory);
        // CPU: particles born on logo A's plane (the engine's 2 x 2 texture, opaque everywhere) and kept there with its colour.
        var cpu = Stay(ParticleSamples.LogoMorph(TextureIdentity, rate: 0, burst: 256));
        Write(directory, "point-set-texture", cpu, cpu.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id);
        // GPU: 64 particles likewise (Color = the point's colour).
        var gpu = WithGpuProgram(MorphFixtures.GpuLogoMorph(TextureIdentity, burst: 64, capacity: 64), program => program with
        {
            Kernels = [program.Kernels[0], GpuDsl.Compile("@Velocity = float3(0, 0, 0);", "update", KernelStage.Update,
                options: new DslLoweringOptions { AttributeDeclarations = program.Attributes })]
        });
        Write(directory, "gpu-point-set-texture", gpu, gpu.Nodes.Single(node => node.Kind.Value == "GpuParticle").Id);
        // The logo sample and its GPU form (procedural logos): after 3 s every particle has arrived on logo B with its colours.
        var logo = ParticleSamples.Create("CpuLogoMorph");
        Write(directory, "logo-morph", logo, logo.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id);
        var gpuLogo = MorphFixtures.GpuLogoMorph(burst: 64, capacity: 64);
        Write(directory, "gpu-logo-morph", gpuLogo, gpuLogo.Nodes.Single(node => node.Kind.Value == "GpuParticle").Id);
        // MorphFixtures.GpuPointSetMorph: its Emission bursts 4,096, particles past the sphere's 325 points get no life,
        // and after 3 s the 325 that live have arrived (orange). Engines check that it spawns at all.
        var gpuMorph = ParticleSamples.Place(MorphFixtures.GpuPointSetMorph(), "GpuPointSetMorph");
        Write(directory, "gpu-point-set-morph", gpuMorph, gpuMorph.Nodes.Single(node => node.Kind.Value == "GpuParticle").Id);
        // liberafx_morph_color_tests: logo A's rule reading the Engine Texture, and the procedural ring rule.
        File.WriteAllBytes(Path.Combine(directory, "point-texture.lfpa"),
            PointSetTable.Extract(cpu).Find(ParticleSamples.LogoFromPointSet)!.AttributeRule!);
        File.WriteAllBytes(Path.Combine(directory, "logo-ring.lfpa"),
            PointSetTable.Extract(logo).Find(ParticleSamples.LogoFromPointSet)!.AttributeRule!);
        Console.WriteLine("Morph colour fixtures written to " + directory);
    }

    /// <summary>The colour a 2 x 2 RGBA8 test texture gives at (u, v) by the Core rule (Clamp; 0 / 255 texels only).</summary>
    public static double[] Expected(byte[] texels, double u, double v)
    {
        var x = Math.Clamp(u * 2 - .5, 0, 1);
        var y = Math.Clamp(v * 2 - .5, 0, 1);
        double Texel(int i, int j, int lane) => texels[(j * 2 + i) * 4 + lane] / 255.0;
        return [.. Enumerable.Range(0, 4).Select(lane =>
            (Texel(0, 0, lane) * (1 - x) + Texel(1, 0, lane) * x) * (1 - y) + (Texel(0, 1, lane) * (1 - x) + Texel(1, 1, lane) * x) * y)];
    }

    private static void Write(string directory, string name, GraphSnapshot graph, Guid node)
    {
        File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllText(Path.Combine(directory, name + ".node.txt"), node.ToString("D"));
    }

    // The CPU sample without its Update writes: particles stay where they were born, with the colour Spawn gave them.
    private static GraphSnapshot Stay(GraphSnapshot graph)
    {
        var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var stage = update.ChildGraph!;
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        stage = stage with { Connections = [.. stage.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId == "signal")] };
        child = child with { Nodes = [.. child.Nodes.Select(node => node.Id == update.Id ? node with { ChildGraph = stage } : node)] };
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == system.Id ? node with { ChildGraph = child } : node)] };
    }

    private static GraphSnapshot EditPointTexture(GraphSnapshot graph, string set, Func<GraphNodeSnapshot, GraphNodeSnapshot> edit)
    {
        var layer = graph.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var card = layer.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.AttributesKind && node.Name == set + " colours");
        var inner = card.ChildGraph! with
        {
            Nodes = [.. card.ChildGraph!.Nodes.Select(node => node.Kind.Value == PointAttributeCompilation.TextureKind ? edit(node) : node)]
        };
        var attributes = layer.ChildGraph with { Nodes = [.. layer.ChildGraph.Nodes.Select(node => node.Id == card.Id ? node with { ChildGraph = inner } : node)] };
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = attributes } : node)] };
    }

    private static GpuProgram GpuProgram(GraphSnapshot graph)
    {
        var node = graph.Nodes.Single(item => item.Kind.Value == "GpuParticle");
        var parameter = node.Parameters!.Single(item => item.Id == GpuParticleEditorService.ParameterId);
        return parameter.Value.Deserialize<GpuEditorState>(GpuParticleEditorService.Json)!.Program;
    }

    private static GraphSnapshot WithGpuProgram(GraphSnapshot graph, Func<GpuProgram, GpuProgram> edit)
    {
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node =>
            {
                if (node.Kind.Value != "GpuParticle") return node;
                var parameter = node.Parameters!.Single(item => item.Id == GpuParticleEditorService.ParameterId);
                var state = parameter.Value.Deserialize<GpuEditorState>(GpuParticleEditorService.Json)!;
                state = state with { Program = edit(state.Program) };
                return node with { Parameters = [.. node.Parameters!.Select(item => item.Id == parameter.Id
                    ? item with { Value = JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json) } : item)] };
            })]
        };
    }

    private static float[] GpuColor(KernelGraph kernel, float[] source, float[] target, float age)
    {
        var state = new Dictionary<string, float[]>(StringComparer.Ordinal)
        {
            ["SourceColor"] = source, ["TargetColor"] = target, ["Age"] = [age], ["Home"] = [0, 0, 0], ["Target"] = [0, 0, 0],
            ["Position"] = [0, 0, 0], ["Color"] = [0, 0, 0, 0]
        };
        Evaluate(kernel, state);
        return state["Color"];
    }

    /// <summary>Evaluates a lowered kernel for one particle with Core's node values (#291).</summary>
    private static void Evaluate(KernelGraph kernel, Dictionary<string, float[]> state)
    {
        var values = new Dictionary<string, float[]>(StringComparer.Ordinal);
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        float[] Value(string id)
        {
            if (values.TryGetValue(id, out var cached)) return cached;
            var node = nodes[id];
            var inputs = node.Inputs.Select(Value).ToArray();
            var width = node.Type switch { GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4, _ => 1 };
            float Lane(int input, int lane) => inputs[input].Length == 1 ? inputs[input][0] : inputs[input][lane];
            float[] Map(Func<int, float> lane) => [.. Enumerable.Range(0, width).Select(lane)];
            var result = node.Op switch
            {
                GpuOp.Constant => [.. node.Value.Select(value => (float)value)],
                GpuOp.ReadAttribute => [.. state[node.Attribute!]],
                GpuOp.ReadUniform => node.Uniform == "deltaTime" ? [1f / 60] : [0f, 0, 0],
                GpuOp.Add => Map(lane => Lane(0, lane) + Lane(1, lane)),
                GpuOp.Sub => Map(lane => Lane(0, lane) - Lane(1, lane)),
                GpuOp.Mul => Map(lane => Lane(0, lane) * Lane(1, lane)),
                GpuOp.Div => Map(lane => Lane(1, lane) == 0 ? 0 : Lane(0, lane) / Lane(1, lane)),
                GpuOp.Max => Map(lane => Math.Max(Lane(0, lane), Lane(1, lane))),
                GpuOp.LessThan => Map(lane => Lane(0, lane) < Lane(1, lane) ? 1 : 0),
                GpuOp.Select => Map(lane => inputs[0][0] != 0 ? Lane(1, lane) : Lane(2, lane)),
                GpuOp.Saturate => Map(lane => CoreValues.Saturate(Lane(0, lane))),
                GpuOp.Ease => Map(lane => CoreValues.Ease(Lane(0, lane), Lane(1, lane))),
                GpuOp.Lerp => Map(lane => CoreValues.Lerp(Lane(0, lane), Lane(1, lane), Lane(2, lane))),
                GpuOp.Compose => [.. inputs.SelectMany(input => input)],
                GpuOp.Component => [inputs[0][node.ComponentIndex!.Value]],
                _ => throw new InvalidOperationException($"The morph colour evaluator does not run {node.Op}.")
            };
            values[id] = result;
            return result;
        }
        var stores = kernel.Writes.Select(write => (write.Attribute, Value: Value(write.Value))).ToArray();
        foreach (var (attribute, value) in stores) state[attribute] = value;
    }

    private static void Reject(GraphSnapshot graph, string message)
    {
        try { SpawnableGroupPackage.Compile(graph); }
        catch (InvalidDataException error) when (error.Message.Contains(message, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"An error mentioning \"{message}\" was expected.");
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native morph colour operation failed: " + result);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AttributesPreview(byte[] rule, uint ruleBytes, float[] vertices, uint count, float[] colors);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Timing(ulong host, byte[] container, ulong instance, byte[] id, uint index, out double age, out double life);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Identities(ulong host, byte[]? buffer, uint capacity, out uint bytes, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetTexture(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string identity, uint width, uint height, byte[] rgba, uint srgb);
}
