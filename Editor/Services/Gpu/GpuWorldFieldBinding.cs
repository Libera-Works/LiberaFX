using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Gpu;

// World Fields read by GPU particles (#82 W6-1). Before the Field layers are stripped, every GPU
// program that reads a Field gets the effect's Field table (its reads lower to indices into it),
// and those Fields are flagged so the CPU world packs their bindings for upload each frame.
public static class GpuWorldFieldBinding
{
    public static (GraphSnapshot Graph, WorldFieldTable Table) Bind(GraphSnapshot graph, WorldFieldTable table)
    {
        var used = new HashSet<string>(StringComparer.Ordinal);
        var bound = Rewrite(FluidPushes.Bind(graph, table, used), table, used);
        if (used.Count == 0) return (bound, table);
        var fields = table.Fields.Select(field => used.Contains(field.Name) ? field with { Gpu = true } : field).ToArray();
        return (bound, table with { Fields = fields });
    }

    // Null when the program reads no Scene Depth Field.
    private static GpuProgram? BindSceneDepth(GpuProgram program, WorldFieldTable table, string owner)
    {
        var touched = false;
        // #208: an SDF Collide becomes math here, so its radius from the size is taken first.
        var kernels = program.Kernels.Select(kernel => kernel.Nodes.Any(node => GpuSdfCollide.Applies(node, table)) ? GpuCollideRadius.Lower(kernel) : kernel)
            .Select(kernel => kernel with
        {
            Nodes = kernel.Nodes.SelectMany(node => GpuSdfCollide.Applies(node, table) ? Touch(GpuSdfCollide.Expand(node)) : [node]).Select(node =>
            {
                if (node.Op == GpuOp.WorldField && node.Resource is { } name && table.SceneDepth(name) is { } depth)
                {
                    var selector = node.ComponentIndex ?? 0;
                    if (!GpuSceneDepth.Outputs.Values.Contains(selector))
                        throw new InvalidDataException($"'{owner}' reads {GpuWorldFields.Format(name, selector)}; a Scene Depth Field has Inside, Distance, Direction and Nearest Point.");
                    touched = true;
                    return node with { Op = GpuOp.SceneDepth, Value = [depth.Thickness] };
                }
                if (node.Op == GpuOp.SceneCollide && node.Resource != GpuSceneDepth.SlotId) // that is Collide Scene Depth, which needs no Field
                {
                    var collided = table.SceneDepth(node.Resource ?? "") ?? throw new InvalidDataException(
                        $"Collide in '{owner}' needs a Scene Depth Field or an SDF Field; add one to the World Field graph and choose it ('{node.Resource}').");
                    touched = true;
                    return node with { Value = [collided.Thickness] };
                }
                return node;
            }).ToList()
        }).ToList();
        return touched ? program with { Kernels = kernels } : null;

        // An SDF Collide changes the program even when no Scene Depth is read.
        IReadOnlyList<GpuNode> Touch(IReadOnlyList<GpuNode> nodes)
        {
            touched = true;
            return nodes;
        }
    }

    /// <summary>The branches of the shader that a read of a Field takes, as Core packs its row (Core/Source/Fields/LbWorldField.cpp, pack).</summary>
    internal static GpuFieldKinds Kinds(WorldFieldTable table, WorldFieldDefinition field) => field.Kind switch
    {
        WorldFieldKind.CollectParticles => field.Shape == WorldFieldShape.Ribbon ? GpuFieldKinds.Ribbon : GpuFieldKinds.Points,
        WorldFieldKind.PublishAttractor or WorldFieldKind.CollectFields => GpuFieldKinds.Published,
        WorldFieldKind.CollectExternal => GpuFieldKinds.Shapes,
        WorldFieldKind.Procedural => GpuFieldKinds.Procedural,
        WorldFieldKind.Simulation => GpuFieldKinds.Simulation,
        WorldFieldKind.Sdf => GpuFieldKinds.Sdf,
        // A Particle Field is read as a fluid with one grid.
        WorldFieldKind.CollectFluids or WorldFieldKind.Gather => GpuFieldKinds.Fluid,
        WorldFieldKind.Composite when field.Composite is { First: >= 0 } composite => composite.Steps.SelectMany(step => new[] { step.B, step.Weight }).Prepend(composite.First).Where(row => row >= 0)
            .Aggregate(composite.Steps.Any(step => step.Operation == WorldFieldCompositeOperation.Carry) ? GpuFieldKinds.Composite | GpuFieldKinds.Carry : GpuFieldKinds.Composite,
                (kinds, row) => kinds | Kinds(table, table.Fields[row])),
        _ => GpuFieldKinds.All
    };

    private static GraphSnapshot Rewrite(GraphSnapshot graph, WorldFieldTable table, HashSet<string> used)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (GpuParticleEditorService.IsFluid(node.Kind)) return node; // FluidPushes
            if (node.KindDomain == "GpuParticle")
            {
                var state = GpuParticleEditorService.ReadState(node);
                // W7c: World Field reads of a Scene Depth Field and Collide nodes become the Scene Depth ops.
                if (BindSceneDepth(state.Program, table, node.Name) is { } depthProgram)
                {
                    state = state with { Program = depthProgram };
                    changed = true;
                    node = node with
                    {
                        Parameters = (node.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId)
                            .Append(new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState",
                                JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))).ToArray()
                    };
                }
                var reads = GpuWorldFields.Used(state.Program);
                if (reads.Count == 0) return node;
                foreach (var name in reads)
                {
                    _ = table.IndexOf(name, node.Name);
                    used.Add(name);
                }
                var program = state.Program with
                {
                    WorldFields = table.Fields.Select(field => field.Name).ToList(), WorldFieldKinds = table.Fields.Select(field => (uint)Kinds(table, field)).ToList()
                };
                var value = JsonSerializer.SerializeToElement(state with { Program = program }, GpuParticleEditorService.Json);
                changed = true;
                return node with
                {
                    Parameters = (node.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId)
                        .Append(new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState", value)).ToArray()
                };
            }
            if (node.ChildGraph is { } child)
            {
                var rewritten = Rewrite(child, table, used);
                if (!ReferenceEquals(rewritten, child)) { changed = true; return node with { ChildGraph = rewritten }; }
            }
            return node;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }
}
