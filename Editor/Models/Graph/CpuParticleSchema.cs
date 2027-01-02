using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>CPU stages are ordinary graphs, but are execution scopes, never parent values.</summary>
public static class CpuParticleSchema
{
    public const string Prefix = "CpuParticle";
    public static bool IsContainer(GraphNodeKind kind) => Name(kind) == "CpuParticle";
    public static bool IsStage(GraphNodeKind kind) => Name(kind) is "CpuParticleSpawn" or "CpuParticleUpdate";
    public static bool HasChild(GraphNodeKind kind) => IsContainer(kind) || DirectDrawSchema.IsNode(kind) || IsStage(kind) || ParticleEmission.IsStage(kind) ||
        RenderGraphSchema.IsRenderer(kind) || ProceduralGraph.IsOwner(kind);
    public static string Name(GraphNodeKind kind) =>
        GraphNodeDefinition.Find(kind)?.TypeName ?? kind.Value;
    public static bool IsBoundary(GraphNodeKind kind) => Name(kind).StartsWith("CpuParticleInput", StringComparison.Ordinal) ||
        Name(kind).StartsWith("CpuParticleOutput", StringComparison.Ordinal);
    public static bool IsInput(GraphNodeKind kind) => Name(kind).StartsWith("CpuParticleInput", StringComparison.Ordinal);
    public static bool IsOutput(GraphNodeKind kind) => Name(kind).StartsWith("CpuParticleOutput", StringComparison.Ordinal);
    /// <summary>A renderer drawn once per particle (Sprite, Model, Metaball, project renderers); not the Ribbon renderers.</summary>
    public static bool IsRenderer(GraphNodeKind kind) =>
        GraphNodeDefinition.Find(kind)?.IsCpuRenderer == true && !RibbonRendererSchema.Is(kind);
    /// <summary>
    /// A Ribbon renderer card (CPU / GPU Ribbon Renderer, Direct Ribbon Renderer): it draws a ◆ topology (empty until the
    /// user picks one) or a Direct Draw's Points (RibbonRendererSchema).
    /// </summary>
    public static bool IsRibbonRenderer(GraphNodeKind kind) => RibbonRendererSchema.Is(kind);
    public static bool IsStageOnly(GraphNodeKind kind) => Name(kind).StartsWith(Prefix, StringComparison.Ordinal) &&
        !HasChild(kind) && !IsRenderer(kind) && !IsRendererInput(kind) && !IsConstraintCard(kind);
    /// <summary>A card inside a Constraint of a particle's Connect (#193): the Constraint Solver or a Constraint Shape.</summary>
    public static bool IsConstraintCard(GraphNodeKind kind) => Name(kind) is "CpuParticleConstraintSolver" or "CpuParticleConstraintShape";
    /// <summary>A renderer input pin node inside a particle or Direct Draw: Input Material or Input Model.</summary>
    public static bool IsRendererInput(GraphNodeKind kind) => Name(kind) is "CpuParticleInputMaterial" or "CpuParticleInputModel";
    public static string PortId(Guid id) => "cpu:" + id.ToString("D");
    public static IEnumerable<GraphNodeSnapshot> Boundaries(GraphSnapshot? child) =>
        (child?.Nodes.Where(item => IsRendererInput(item.Kind)) ?? [])
        .Concat(child?.Nodes.Where(node => IsStage(node.Kind)).SelectMany(node =>
            node.ChildGraph?.Nodes.Where(item => IsBoundary(item.Kind)) ?? []) ?? []);

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, GraphSnapshot? child)
    {
        if (!IsContainer(definition.Kind) && !DirectDrawSchema.IsNode(definition.Kind) && !GraphLayers.IsParticle(definition.Kind))
        {
            return definition;
        }
        // #181: a GPU Particle shows one pin per renderer input (its cards' Material / Model) after its own ports.
        var gpu = !IsContainer(definition.Kind) && !DirectDrawSchema.IsNode(definition.Kind);
        var boundaries = gpu ? (child?.Nodes.Where(item => IsRendererInput(item.Kind)).ToArray() ?? []) : Boundaries(child).ToArray();
        var rendererLabels = BuildRendererLabels(child);
        string PortLabel(GraphNodeSnapshot boundary)
        {
            if (child is not null && IsRendererInput(boundary.Kind))
            {
                var edge = child.Connections.FirstOrDefault(c => c.SourceNodeId == boundary.Id);
                if (edge is not null && rendererLabels.TryGetValue(edge.TargetNodeId, out var drawInfo))
                {
                    var portName = GraphNodeDefinition.Find(drawInfo.Kind)?.InputPorts?
                        .FirstOrDefault(p => p.Id == edge.TargetPortId)?.Name ?? "Material";
                    return $"{drawInfo.Label}: {portName}";
                }
            }
            return boundary.Name;
        }
        definition = ParticleEmission.Effective(definition, child);
        // A Direct Draw shows a Points pin and the value inputs of each Ribbon card (RibbonRendererSchema.DirectPins).
        var ribbonPins = DirectDrawSchema.IsNode(definition.Kind)
            ? (child?.Nodes.Where(node => IsRibbonRenderer(node.Kind)) ?? []).SelectMany(RibbonRendererSchema.DirectPins)
            : [];
        var inputPins = boundaries.Where(node => IsInput(node.Kind))
            .Select(node => new GraphInputPortDefinition(PortId(node.Id), PortLabel(node), node.PortType, node.PortCategory));
        if (gpu) return definition with { InputPorts = [.. definition.InputPorts ?? [], .. inputPins] };
        return definition with
        {
            InputPorts = [.. definition.InputPorts ?? [], .. inputPins, .. ribbonPins],
            OutputPorts = [.. boundaries.Where(node => IsOutput(node.Kind))
                .Select(node => new GraphOutputPortDefinition(PortId(node.Id), node.Name, node.PortType, node.PortCategory))]
        };
    }

    private static Dictionary<Guid, (GraphNodeKind Kind, string Label)> BuildRendererLabels(GraphSnapshot? child)
    {
        var result = new Dictionary<Guid, (GraphNodeKind, string)>();
        if (child is null) return result;
        var draws = child.Nodes.Where(n => RendererInputs.IsCard(n.Kind)).ToArray();
        for (var i = 0; i < draws.Length; i++)
        {
            var draw = draws[i];
            var defName = GraphNodeDefinition.Find(draw.Kind)?.Name;
            string label;
            if (!string.IsNullOrWhiteSpace(draw.Name) && draw.Name != defName)
            {
                label = draws.Length > 1 ? $"{draw.Name} #{i + 1}" : draw.Name;
            }
            else
            {
                var shortName = RendererDrawings.Is(draw.Kind, RendererDrawings.Sprite, gpu: false) ? "CPU Sprite Renderer"
                    : (defName ?? draw.Name).Replace("CPU Particle ", "", StringComparison.Ordinal);
                label = draws.Length > 1 ? $"{shortName} #{i + 1}" : shortName;
            }
            result[draw.Id] = (draw.Kind, label);
        }
        return result;
    }

    public static GraphSnapshot CreateChild(GraphNodeKind kind)
    {
        GraphNodeSnapshot Node(string name, double x, double y, GraphSnapshot? child = null,
            params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == name);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType,
                definition.PortCategory, ChildGraph: child,
                Parameters: values.Length == 0 ? null : values.Select(v =>
                    new NodeParameterSnapshot(v.Id, v.Type, JsonSerializer.SerializeToElement(v.Value))).ToArray());
        }
        if (RenderGraphSchema.IsRenderer(kind)) return RenderGraphSchema.CreateDefault(kind);
        if (ProceduralGraph.IsOwner(kind)) return ProceduralGraph.CreateDefault(kind, Guid.NewGuid());
        if (DirectDrawSchema.IsNode(kind)) return DirectDrawSchema.CreateChild();
        if (IsContainer(kind))
        {
            // The default renderer is named by its CPU particle card, as + Add Renderer names it.
            var spriteDefinition = RendererDrawings.Card(RendererDrawings.Sprite, gpu: false);
            var draw = Node(spriteDefinition.TypeName, 720, 80,
                RenderGraphSchema.CreateDefault(spriteDefinition.Kind)) with
            {
                Name = spriteDefinition.Card(RendererCardContext.CpuParticle)?.Name ?? spriteDefinition.Name
            };
            var inputMat = Node("CpuParticleInputMaterial", 480, 220);
            return new([Node("CpuParticleSpawn", 80, 80, CreateChild(new("CpuParticleSpawn"))),
                Node("CpuParticleUpdate", 400, 80, CreateChild(new("CpuParticleUpdate"))),
                draw,
                inputMat], [new(inputMat.Id, draw.Id, "material", "value")]);
        }
        if (ParticleEmission.IsStage(kind)) return ParticleEmission.Create(Guid.NewGuid(), 30, 0).ChildGraph!;
        var entry = Node("CpuParticleStageEvent", 80, 60);
        var output = Node("CpuParticleAttributesOutput", Name(kind) == "CpuParticleUpdate" ? 890 : 1060, 60);
        if (Name(kind) == "CpuParticleUpdate")
        {
            var input = Node("CpuParticleAttributesInput", 80, 210);
            var motion = Node("CpuParticleIntegrateMotion", 420, 210, null,
                ("acceleration", "vector3", new double[] { 0, -9.81, 0 }));
            return new([entry, input, motion, output],
            [
                new(entry.Id, output.Id, "signal", "then"),
                new(input.Id, motion.Id, "position", "position"),
                new(input.Id, motion.Id, "velocity", "velocity"),
                new(input.Id, motion.Id, "delta", "stepDelta"),
                new(motion.Id, output.Id, "position", "position"),
                new(motion.Id, output.Id, "velocity", "velocity")
            ]);
        }
        var emitter = Node("CpuParticleEmitterInput", 80, 210);
        var decompose = Node("DecomposeTransform", 400, 170);
        var velocity = Node("FloatX3", 400, 390, null, ("value", "vector3", new double[] { 0, 2.5, 0 }));
        var life = Node("Float", 400, 560, null, ("value", "float", 1.5));
        var size = Node("FloatX2", 400, 720, null, ("value", "vector2", new double[] { 0.16, 0.16 }));
        var color = Node("Color", 400, 890, null, ("value", "color", new double[] { 1, 1, 1, 1 }));
        return new([entry, emitter, decompose, velocity, life, size, color, output],
        [
            new(entry.Id, output.Id, "signal", "then"),
            new(emitter.Id, decompose.Id, "matrix", "matrix"),
            new(decompose.Id, output.Id, "position", "position"),
            new(velocity.Id, output.Id, "velocity", null),
            new(life.Id, output.Id, "life", null),
            new(size.Id, output.Id, "size", null),
            new(color.Id, output.Id, "color", null)
        ]);
    }

    /// <summary>A renderer that draws only GPU particles is refused in a CPU particle, with the card to take instead. Asked in a conversion when the particles that run
    /// on the GPU are GPU Particles and before a Ribbon leaves its particle; a file that has such a card opens as before.</summary>
    public static void RefuseGpuRenderers(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes.Where(node => node.ChildGraph is not null))
        {
            if (IsContainer(node.Kind) && node.ChildGraph!.Nodes.FirstOrDefault(item => GraphNodeDefinition.Find(item.Kind)?.RendererTarget == "Gpu") is { } gpu)
                throw new InvalidDataException($"'{gpu.Name}' in the CPU Particle '{node.Name}' draws only GPU particles. " + (RendererDrawings.Of(gpu.Kind) is { } drawing
                    ? $"Take a {RendererDrawings.Card(drawing, gpu: false).Card(RendererCardContext.CpuParticle)!.Name} instead." : "Take a renderer for CPU particles instead."));
            RefuseGpuRenderers(node.ChildGraph!);
        }
    }

    public static void ValidateContext(GraphSnapshot graph, GraphNodeKind? parent = null, bool insideSpawnable = false,
        GraphNodeKind? stageContext = null)
    {
        foreach (var node in graph.Nodes)
        {
            if (IsContainer(node.Kind))
            {
                if (stageContext is not null || parent is { } owner && HasChild(owner))
                {
                    throw new InvalidDataException("CPU Particle containers cannot be nested inside another CPU Particle container or kernel.");
                }
                var stages = node.ChildGraph?.Nodes.Where(item => IsStage(item.Kind)).ToArray() ?? [];
                var childNodesById = node.ChildGraph!.Nodes.ToDictionary(item => item.Id);
                var validContainerConnections = node.ChildGraph.Connections.All(edge =>
                    childNodesById.TryGetValue(edge.SourceNodeId, out var src) &&
                    childNodesById.TryGetValue(edge.TargetNodeId, out var dst) &&
                    RendererInputs.Feeds(src, dst, edge.TargetPortId));
                if (stages.Count(item => Name(item.Kind) == "CpuParticleSpawn") != 1 ||
                    stages.Count(item => Name(item.Kind) == "CpuParticleUpdate") != 1 ||
                    node.ChildGraph!.Nodes.Any(item => !IsStage(item.Kind) &&
                        !IsRenderer(item.Kind) && !IsRibbonRenderer(item.Kind) && !ParticleEmission.IsStage(item.Kind) &&
                        !IsRendererInput(item.Kind) &&
                        item.Kind != GraphNodeKind.Comment && item.Kind != GraphLayers.ParticleConnectKind) ||
                    !validContainerConnections)
                {
                    throw new InvalidDataException("CPU Particle requires exactly one Spawn stage and one Update stage; its graph holds renderers. Edit numeric/Signal work inside its stages.");
                }
            }
            if (DirectDrawSchema.IsNode(node.Kind))
            {
                if (stageContext is not null || parent is { } owner && HasChild(owner))
                    throw new InvalidDataException("Direct Draw cannot be placed inside a particle, kernel or another Direct Draw.");
                DirectDrawSchema.Validate(node);
            }
            if (IsStage(node.Kind) && parent is { } drawOwner && DirectDrawSchema.IsNode(drawOwner))
                throw new InvalidDataException("Direct Draw has no Spawn or Update stage.");
            if (IsRendererInput(node.Kind) && (parent is null || !RendererInputs.IsHolder(parent.Value)))
                throw new InvalidDataException("Particle Input Material and Particle Input Model must be directly inside a CPU / GPU Particle or Direct Draw.");
            if (IsStage(node.Kind) || IsRenderer(node.Kind))
            {
                // #562: a GPU particle has the same stages; its kernels are made of them.
                if (IsStage(node.Kind) && parent == Services.Gpu.GpuParticleEditorService.Kind) continue;
                if (parent is null || !IsContainer(parent.Value) && !DirectDrawSchema.IsNode(parent.Value))
                {
                    throw new InvalidDataException("CPU Particle stages, Sprite Draw, and Particle Input Material must be directly inside CpuParticle.");
                }
            }
            if (IsStageOnly(node.Kind) && !LiberaFx.Converter.Cpu.HostPointSetLowering.IsRuntime(node.Kind) && stageContext is null && (parent is null || !IsStage(parent.Value)))
            {
                throw new InvalidDataException($"'{node.Name}' is only valid directly inside a CPU Spawn/Update stage.");
            }
            if ((IsBoundary(node.Kind) && !IsRendererInput(node.Kind) || Name(node.Kind) == "CpuParticleStageEvent") &&
                (parent is null || !IsStage(parent.Value)))
            {
                throw new InvalidDataException("CPU boundary nodes and Stage Event must be directly in Spawn/Update, not inside a nested Graph Group.");
            }
            if (parent is { } stage && IsStage(stage) &&
                (IsContainer(node.Kind) || node.Kind == GraphNodeKind.SpawnableGroup || node.Kind.Value is "GpuParticle" or "Fluid2D" or "Fluid3D"))
            {
                throw new InvalidDataException("Particle kernels cannot contain simulation containers.");
            }
            if (node.ChildGraph is { } child)
            {
                ValidateContext(child, node.Kind, insideSpawnable || node.Kind == GraphNodeKind.SpawnableGroup,
                    IsStage(node.Kind) || node.Kind == GraphNodeKind.GraphGroup && parent is { Value: "GpuParticle" } ? node.Kind : stageContext); // #360: a group of a kernel
            }
        }
    }
}
