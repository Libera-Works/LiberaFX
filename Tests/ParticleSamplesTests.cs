using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Compilation;
using LibraGpu.Core;

internal static class ParticleSamplesTests
{
    public static void Run()
    {
        foreach (var name in ParticleSamples.Names)
        {
            Console.WriteLine("Validating particle sample: " + name);
            var graph = ParticleSamples.Create(name);
            GraphValidator.ValidateDocument(graph);
            var package = SpawnableGroupPackage.Compile(graph);
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            if (bytes.Length == 0) throw new InvalidOperationException(name + " did not compile.");
            if (name.StartsWith("Cpu", StringComparison.Ordinal))
            {
                using var render = JsonDocument.Parse(package.RootRenderConfiguration);
                var cpuDraw = render.RootElement.GetProperty("cpuParticles")[0];
                if (cpuDraw.GetProperty("assetPath").GetString() != "builtin:procedural-material" ||
                    cpuDraw.GetProperty("proceduralMaterial").GetGuid() == Guid.Empty)
                    throw new InvalidOperationException(name + " requires its procedural glow material.");
            }
            if (name == "Fireworks" && (package.Templates.Count != 2 || package.DestroyRoutes.Count != 1 ||
                package.Templates.Any(template => template.CpuPrograms.Length == 0)))
                throw new InvalidOperationException("Fireworks must execute a launch-to-burst CPU particle lifecycle.");
            // Fluid 2D is its own node kind (#82): never a GPU Particle carrying a fluid.
            foreach (var gpu in graph.Nodes.Where(node => GpuParticleEditorService.IsGpu(node.Kind)))
                if ((gpu.Kind == GpuParticleEditorService.FluidKind) != (GpuParticleEditorService.ReadState(gpu).Fluid2D is not null))
                    throw new InvalidOperationException(name + " must keep fluids on Fluid 2D nodes and particles on GPU Particle nodes.");
            if (name == "GpuCurlTurbulence")
            {
                var node = graph.Nodes.Single(item => item.Kind.Value == "GpuParticle");
                var update = GpuParticleEditorService.ReadState(node).Program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
                if (!update.Nodes.Any(item => item.Op == GpuOp.CurlNoise) ||
                    !update.Nodes.Any(item => item.Op == GpuOp.Turbulence) ||
                    !update.Writes.Any(item => item.Attribute == "Velocity") ||
                    !update.Writes.Any(item => item.Attribute == "Position"))
                {
                    throw new InvalidOperationException("GpuCurlTurbulence must use both noise operations to update particle motion.");
                }
            }
            if (name == "CpuRibbonGlow")
            {
                var sparks = graph.Nodes.Single(node => node.Name == "Sparks");
                var stream = graph.Nodes.Single(node => node.Name == "Ribbon stream");
                var update = sparks.ChildGraph!.Nodes.Single(node => node.Kind.Value == "CpuParticleUpdate").ChildGraph!;
                var table = WorldFieldTable.Extract(graph);
                if (!CpuParticleSchema.IsContainer(stream.Kind) || !table.SystemTags(stream).Contains("Libra.Trail") ||
                    table.Fields.SingleOrDefault() is not { Shape: WorldFieldShape.Ribbon, ExcludeSelf: false } ||
                    !update.Nodes.Any(node => node.Kind.Value == "CpuParticleWorldField" &&
                        node.Parameters?.Any(parameter => parameter.Id == "field" && parameter.Value.GetString() == table.Fields[0].Name) == true))
                    throw new InvalidOperationException("CpuRibbonGlow sparks must read the tagged stream through a ribbon-shaped World Field.");
            }
            if (name == "GpuFluidVelocity")
            {
                var producer = graph.Nodes.Single(node => node.Kind == GpuParticleEditorService.FluidKind);
                var consumer = graph.Nodes.Single(node => node.Name == "Particles following fluid");
                var state = GpuParticleEditorService.ReadState(consumer);
                var fields = state.Program.Fields ?? [];
                var update = state.Program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
                if (GpuParticleEditorService.ReadState(producer).Fluid2D is null || fields.Count != 2 ||
                    fields.Any(field => field.Provider?.ProducerNodeId != producer.Id) ||
                    state.GeneratedResources is { Count: > 0 } ||
                    !update.Nodes.Any(node => node.Op == GpuOp.SampleField && node.Resource == "velocity") ||
                    !update.Nodes.Any(node => node.Op == GpuOp.SampleField && node.Resource == "density") ||
                    !update.Writes.Any(write => write.Attribute == "Position"))
                {
                    throw new InvalidOperationException("GpuFluidVelocity must move particles with the Fluid 2D velocity field and glow by density.");
                }
            }
            var path = Environment.GetEnvironmentVariable("LIBERAFX_AUTHORING_SAMPLE_FIXTURES");
            if (!string.IsNullOrWhiteSpace(path))
            {
                Directory.CreateDirectory(path);
                File.WriteAllBytes(Path.Combine(path, name + ".lfxp"), bytes);
            }
        }
        MeshEmissionCompilationTests.Run();
        foreach (var name in GameEffectTemplates.Names)
        {
            Console.WriteLine("Validating game effect template: " + name);
            var graph = GameEffectTemplates.Create(name, duration: GameEffectTemplates.DefaultDuration(name));
            GraphValidator.ValidateDocument(graph);
            _ = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        }
    }
}
