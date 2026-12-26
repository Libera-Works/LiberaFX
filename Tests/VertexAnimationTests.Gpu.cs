using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Files;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #351 part A (docs/design/vat-model.md section 3): GPU particles draw a Vertex Animation.
internal static partial class VertexAnimationTests
{
    /// <summary>
    /// The effect vertex-animation-gpu.lfxp: the boxes of <see cref="Moving"/> at the same places and times, each drawn by one GPU particle.
    /// The first one is born with the effect and has seven slots without a particle beside it; the second is born at 0.25 s; the pin of the
    /// third holds 0.75; the last does not loop.
    /// </summary>
    internal static GraphSnapshot MovingOnGpu()
    {
        var root = new ParticleSamples.Builder();
        var model = GltfAnimatedModel.Read(GltfFile.Read(Crate()));
        Guid Card(string name, string loop)
        {
            var id = root.Add(VertexAnimationCard.NodeKind, name, (VertexAnimationCard.LoopParameter, "string", loop));
            root.Replace(id, VertexAnimationCard.With(root.Node(id), model, "00", PreviewNativeLibrary.ResolveLibraryPath()));
            return id;
        }
        Guid loops = Card("Again and again", "on"), once = Card("Once", "off");
        void Particle(string name, double x, Guid card, uint capacity, double rate, double burst, double? place = null)
        {
            var id = ParticleSamples.GlowGpuParticle(root, name, capacity, rate, burst,
                FormattableString.Invariant($"@Position = float3({x:0.0}, 0, 0); @Velocity = float3(0, 0, 0); @Lifetime = 1000.0; @Size = float2(1, 1); @Color = float4(1, 1, 1, 1);"),
                "@Position = @Position;");
            var gpu = root.Node(id);
            var state = GpuParticleEditorService.ReadState(gpu);
            state.RendererSettings["renderStep"] = new GpuRendererSettings(SizeScale: 1, Renderer: GpuSpriteRenderer.Model);
            gpu = GpuParticleEditorService.WithState(gpu, state);
            (gpu, var pin) = GpuRenderGraph.RendererPin(gpu, RendererInputs.ModelPort);
            if (place is { } value) gpu = gpu with { ChildGraph = Wired(gpu.ChildGraph!, value) };
            root.Replace(id, gpu);
            root.Wire(card, id, pin, "value");
        }
        Particle("From the start", -4.5, loops, 8, 0, 1);
        Particle("Later", -1.5, loops, 1, 4, 0);
        Particle("Wired", 1.5, loops, 1, 0, 1, .75);
        Particle("Without a loop", 4.5, once, 1, 0, 1);
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    private static void Gpu()
    {
        var root = MovingOnGpu();
        GraphValidator.ValidateDocument(root);
        var package = SpawnableGroupPackage.Compile(root);
        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
        var bindings = programs.RootElement.GetProperty("programs").EnumerateArray()
            .Select(program => program.GetProperty("delivery").GetProperty("rendererBindings")[0]).ToArray();
        var cards = root.Nodes.Where(node => VertexAnimationPins.Is(node.Kind)).Select(node => node.Id).ToHashSet();
        Require(bindings.Length == 4, "four GPU particles");
        foreach (var binding in bindings)
        {
            var place = binding.GetProperty("renderGraph").GetProperty("outputs").EnumerateArray().Single(output => output.GetProperty("id").GetString() == VertexAnimationPins.PinId);
            Require(binding.GetProperty("animationOffset").GetInt32() == place.GetProperty("offset").GetInt32() && place.GetProperty("width").GetInt32() == 1 &&
                cards.Contains(binding.GetProperty("proceduralModel").GetGuid()), "a GPU renderer says where its place in the animation is: " + binding.GetRawText());
        }
        foreach (var engine in new[] { "Unreal", "Unity", "Godot" }) EffectBinary.Compile(root, engine);
        // The frames travel once, as for CPU particles.
        Require(SpawnableGroupPackageBinary.Serialize(package).Length < 2 * SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Moving())).Length, "the frames are in the package once");

        // Without a Vertex Animation the pin and its wire are not compiled.
        var box = new ParticleSamples.Builder();
        var still = box.Add("ProceduralModel", "Box");
        var wired = root.Nodes.Single(node => node.Name == "Wired");
        using var other = JsonDocument.Parse(SpawnableGroupPackage.Compile(root with
        {
            Nodes = [.. root.Nodes, box.Node(still)],
            Connections = [.. root.Connections.Select(edge => edge.TargetNodeId == wired.Id && cards.Contains(edge.SourceNodeId) ? edge with { SourceNodeId = still } : edge)]
        }).RootGpuPrograms);
        Require(other.RootElement.GetRawText().Split("\"animationOffset\"").Length - 1 == 3, "a Procedural Model has no place in an animation");
    }
}
