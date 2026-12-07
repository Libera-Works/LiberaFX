using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>CPU stages are ordinary graphs, but are execution scopes, never parent values.</summary>
public static class CpuParticleSchema
{
    public const string Prefix = "CpuParticle";
    public static bool IsContainer(GraphNodeKind kind) => Name(kind) == "CpuParticle";
    public static bool IsStage(GraphNodeKind kind) => Name(kind) is "CpuParticleSpawn" or "CpuParticleUpdate";
    public static bool HasChild(GraphNodeKind kind) => IsContainer(kind) || IsStage(kind) || ParticleEmission.IsStage(kind) ||
        RenderGraphSchema.IsRenderer(kind);
    public static string Name(GraphNodeKind kind) =>
        GraphNodeDefinition.Find(kind)?.TypeName ?? kind.Value;
    public static bool IsBoundary(GraphNodeKind kind) => Name(kind).StartsWith("CpuParticleInput", StringComparison.Ordinal) ||
        Name(kind).StartsWith("CpuParticleOutput", StringComparison.Ordinal);
    public static bool IsInput(GraphNodeKind kind) => Name(kind).StartsWith("CpuParticleInput", StringComparison.Ordinal);
    public static bool IsOutput(GraphNodeKind kind) => Name(kind).StartsWith("CpuParticleOutput", StringComparison.Ordinal);
    public static bool IsRenderer(GraphNodeKind kind) =>
        GraphNodeDefinition.Find(kind)?.IsCpuRenderer == true || Name(kind) == "CpuParticleSpriteDraw";
    /// <summary>
    /// A particle's Ribbon renderer: a Ribbon Draw inside the CPU / GPU particle that draws a ◆ topology
    /// (empty until the user picks one). Compilation moves it next to the particle (TopologyLayer.Lower).
    /// </summary>
    public static bool IsRibbonRenderer(GraphNodeKind kind) => kind == TopologyLayer.DrawKind;
    public static bool IsStageOnly(GraphNodeKind kind) => Name(kind).StartsWith(Prefix, StringComparison.Ordinal) &&
        !HasChild(kind) && !IsRenderer(kind) && Name(kind) != "CpuParticleInputMaterial";
    public static string PortId(Guid id) => "cpu:" + id.ToString("D");
    public const string RendererReferenceType = "CpuParticleRendererRef";
    public const string RendererReferencePrefix = "cpu-renderer:";
    public const string SharedRendererRolesKind = "CpuRibbonSpriteRoles";
    public static bool SharedRendererRolesAvailable => true;
    public static bool SpawnableSharedRendererExportAvailable => true;
    public static string RendererPortId(Guid id) => RendererReferencePrefix + id.ToString("D");
    public static IEnumerable<GraphNodeSnapshot> Boundaries(GraphSnapshot? child) =>
        (child?.Nodes.Where(item => Name(item.Kind) == "CpuParticleInputMaterial") ?? [])
        .Concat(child?.Nodes.Where(node => IsStage(node.Kind)).SelectMany(node =>
            node.ChildGraph?.Nodes.Where(item => IsBoundary(item.Kind)) ?? []) ?? []);

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, GraphSnapshot? child,
        bool? includeRendererReferences = null)
    {
        if (!IsContainer(definition.Kind))
        {
            return definition;
        }
        var boundaries = Boundaries(child).ToArray();
        var rendererLabels = BuildRendererLabels(child);
        IEnumerable<GraphNodeSnapshot> rendererReferences =
            (includeRendererReferences ?? true) && child is not null
                ? child.Nodes.Where(node => Name(node.Kind) == "CpuParticleSpriteDraw")
                : [];
        string PortLabel(GraphNodeSnapshot boundary)
        {
            if (child is not null && Name(boundary.Kind) == "CpuParticleInputMaterial")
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
        return definition with
        {
            InputPorts = [.. definition.InputPorts ?? [], .. boundaries.Where(node => IsInput(node.Kind))
                .Select(node => new GraphInputPortDefinition(PortId(node.Id), PortLabel(node), node.PortType, node.PortCategory))],
            OutputPorts = [.. boundaries.Where(node => IsOutput(node.Kind))
                .Select(node => new GraphOutputPortDefinition(PortId(node.Id), node.Name, node.PortType, node.PortCategory)),
                .. rendererReferences
                    .Select(node => new GraphOutputPortDefinition(RendererPortId(node.Id),
                        rendererLabels[node.Id].Label, RendererReferenceType, GraphPortCategory.Parameter)
                        { Advanced = true })]
        };
    }

    public static bool ContainsSharedRendererRoles(GraphSnapshot graph) =>
        graph.Nodes.Any(node => Name(node.Kind) == SharedRendererRolesKind ||
            (IsContainer(node.Kind) && ParticleTopology.Read(node.Parameters) is { RibbonRendererId: { } rid } && rid != Guid.Empty) ||
            node.ChildGraph is { } child && ContainsSharedRendererRoles(child)) ||
        graph.Connections.Any(edge => edge.SourcePortId?.StartsWith(RendererReferencePrefix,
            StringComparison.Ordinal) == true);

    public static bool TryResolveSharedRendererRoles(GraphSnapshot root, Guid systemId,
        out Guid ribbon, out Guid sprite, out string error)
    {
        ribbon = sprite = Guid.Empty;
        error = "Cpu.SharedRoles.Invalid";
        var systems = root.Nodes.Where(node => node.Id == systemId && IsContainer(node.Kind)).ToArray();
        if (systems.Length != 1 || systems[0].ChildGraph is not { } child)
            return false;
        var draws = child.Nodes.Where(node => IsRenderer(node.Kind)).ToArray();
        if (draws.Length != 2 || draws.Any(node => Name(node.Kind) != "CpuParticleSpriteDraw") ||
            draws.Select(node => node.Id).Distinct().Count() != 2)
        {
            error = "Cpu.SharedRoles.TwoDraws";
            return false;
        }
        var roles = root.Nodes.Where(node => Name(node.Kind) == SharedRendererRolesKind &&
            root.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.SourceNodeId == systemId)).ToArray();
        if (roles.Length == 0 && ParticleTopology.Read(systems[0].Parameters) is { } settings)
        {
            var boundRibbons = settings.TopologyId != Guid.Empty
                ? draws.Where(node => ParticleTopology.ReadRendererTopologyId(node.Parameters) == settings.TopologyId).ToArray()
                : [];
            if (boundRibbons.Length == 1)
            {
                var boundRibbonId = boundRibbons[0].Id;
                ribbon = boundRibbonId;
                sprite = draws.First(node => node.Id != boundRibbonId).Id;
                error = string.Empty;
                return true;
            }
            if (settings.RibbonRendererId is { } inlineRibbon &&
                inlineRibbon != Guid.Empty &&
                draws.Any(node => node.Id == inlineRibbon))
            {
                var resolvedSprite = settings.SpriteRendererId is { } inlineSprite &&
                    inlineSprite != Guid.Empty && inlineSprite != inlineRibbon &&
                    draws.Any(node => node.Id == inlineSprite)
                    ? inlineSprite
                    : draws.First(node => node.Id != inlineRibbon).Id;
                ribbon = inlineRibbon;
                sprite = resolvedSprite;
                error = string.Empty;
                return true;
            }
        }
        if (roles.Length != 1)
        {
            error = "Cpu.SharedRoles.OneRoleNode";
            return false;
        }
        var role = roles[0];
        var edges = root.Connections.Where(edge => edge.TargetNodeId == role.Id).ToArray();
        if (edges.Length != 2 || root.Connections.Any(edge => edge.SourceNodeId == role.Id))
            return false;

        bool Resolve(string targetPort, out Guid id)
        {
            id = Guid.Empty;
            var matches = edges.Where(edge => edge.TargetPortId == targetPort).ToArray();
            if (matches.Length != 1 || matches[0].SourceNodeId != systemId ||
                matches[0].SourcePortId is not { } port ||
                !port.StartsWith(RendererReferencePrefix, StringComparison.Ordinal) ||
                !Guid.TryParseExact(port[RendererReferencePrefix.Length..], "D", out var parsedId) ||
                port != RendererPortId(parsedId) || draws.All(node => node.Id != parsedId))
                return false;
            id = parsedId;
            return true;
        }

        if (!Resolve("ribbon", out var selectedRibbon) ||
            !Resolve("sprite", out var selectedSprite) || selectedRibbon == selectedSprite)
            return false;
        if (root.Connections.Any(edge => edge.SourceNodeId == systemId &&
                edge.SourcePortId?.StartsWith(RendererReferencePrefix, StringComparison.Ordinal) == true &&
                edge.TargetNodeId != role.Id))
            return false;
        ribbon = selectedRibbon;
        sprite = selectedSprite;
        error = string.Empty;
        return true;
    }

    public static GraphSnapshot RemoveSharedRendererRoles(GraphSnapshot root, Guid systemId,
        out Guid ribbon, out Guid sprite)
    {
        if (!TryResolveSharedRendererRoles(root, systemId, out ribbon, out sprite, out var error))
            throw new InvalidDataException(error);
        var role = root.Nodes.SingleOrDefault(node => Name(node.Kind) == SharedRendererRolesKind &&
            root.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.SourceNodeId == systemId));
        if (role is null)
        {
            return root with
            {
                Nodes = root.Nodes.Select(node =>
                {
                    if (node.Id != systemId || ParticleTopology.Read(node.Parameters) is not { } settings)
                        return node;
                    var cleared = ParticleTopology.Encode(settings with { RibbonRendererId = null, SpriteRendererId = null });
                    var updatedChild = node.ChildGraph is { } child
                        ? child with
                        {
                            Nodes = child.Nodes.Select(c => IsRenderer(c.Kind) && c.Parameters is not null
                                ? c with { Parameters = c.Parameters.Where(p => p.Id != ParticleTopology.RendererTopologyParameterId).ToArray() }
                                : c).ToArray()
                        }
                        : null;
                    return node with
                    {
                        Parameters = (node.Parameters ?? []).Select(p =>
                            p.Id == ParticleTopology.ParameterId
                                ? new NodeParameterSnapshot(p.Id, p.Type, cleared)
                                : p).ToArray(),
                        ChildGraph = updatedChild
                    };
                }).ToArray()
            };
        }
        return root with
        {
            Nodes = root.Nodes.Where(node => node.Id != role.Id).ToArray(),
            Connections = root.Connections.Where(edge => edge.TargetNodeId != role.Id).ToArray()
        };
    }

    public static bool TryResolveChildSharedRendererRoles(GraphSnapshot root, IReadOnlyList<Guid> instancePath,
        Guid systemId, out Guid ribbon, out Guid sprite, out string error)
    {
        ribbon = sprite = Guid.Empty;
        error = "Cpu.SharedRoles.Invalid";
        if (instancePath.Count == 0) return false;
        var scope = root;
        foreach (var id in instancePath)
        {
            var matches = scope.Nodes.Where(node => node.Id == id && node.Kind == GraphNodeKind.SpawnableGroup).ToArray();
            if (matches.Length != 1 || matches[0].ChildGraph is not { } child) return false;
            scope = child;
        }
        return TryResolveSharedRendererRoles(scope, systemId, out ribbon, out sprite, out error);
    }

    public static GraphSnapshot RemoveChildSharedRendererRoles(GraphSnapshot root, IReadOnlyList<Guid> instancePath,
        Guid systemId, out Guid ribbon, out Guid sprite)
    {
        if (!TryResolveChildSharedRendererRoles(root, instancePath, systemId, out ribbon, out sprite, out var error))
            throw new InvalidDataException(error);
        GraphSnapshot Rewrite(GraphSnapshot scope, int depth)
        {
            if (depth == instancePath.Count)
                return RemoveSharedRendererRoles(scope, systemId, out _, out _);
            return scope with
            {
                Nodes = scope.Nodes.Select(node => node.Id == instancePath[depth]
                    ? node with { ChildGraph = Rewrite(node.ChildGraph!, depth + 1) }
                    : node).ToArray()
            };
        }
        return Rewrite(root, 0);
    }

    private static Dictionary<Guid, (GraphNodeKind Kind, string Label)> BuildRendererLabels(GraphSnapshot? child)
    {
        var result = new Dictionary<Guid, (GraphNodeKind, string)>();
        if (child is null) return result;
        var draws = child.Nodes.Where(n => IsRenderer(n.Kind)).ToArray();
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
                var shortName = Name(draw.Kind) switch
                {
                    "CpuParticleSpriteDraw" => "CPU Sprite Renderer",
                    "CpuParticleSpriteAnimationDraw" => "CPU Sprite Animation Renderer",
                    _ => (defName ?? draw.Name).Replace("CPU Particle ", "", StringComparison.Ordinal)
                };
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
        if (IsContainer(kind))
        {
            var draw = Node("CpuParticleSpriteDraw", 720, 80,
                RenderGraphSchema.CreateDefault(GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw").Kind),
                ("blendMode", "string", "Alpha"));
            var inputMat = Node("CpuParticleInputMaterial", 480, 220);
            return new([Node("CpuParticleSpawn", 80, 80, CreateChild(new("CpuParticleSpawn"))),
                Node("CpuParticleUpdate", 400, 80, CreateChild(new("CpuParticleUpdate"))),
                draw,
                inputMat], [new(inputMat.Id, draw.Id, "material", "value")]);
        }
        if (ParticleEmission.IsStage(kind)) return ParticleEmission.Create(Guid.NewGuid(), 30, 0).ChildGraph!;
        var entry = Node("CpuParticleStageEvent", 80, 60);
        var output = Node("CpuParticleAttributesOutput", Name(kind) == "CpuParticleUpdate" ? 780 : 960, 60);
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
                    Name(src.Kind) == "CpuParticleInputMaterial" &&
                    (IsRenderer(dst.Kind) && edge.TargetPortId == "material" ||
                     IsRibbonRenderer(dst.Kind) && edge.TargetPortId == "proceduralMaterial"));
                if (stages.Count(item => Name(item.Kind) == "CpuParticleSpawn") != 1 ||
                    stages.Count(item => Name(item.Kind) == "CpuParticleUpdate") != 1 ||
                    node.ChildGraph!.Nodes.Any(item => !IsStage(item.Kind) &&
                        !IsRenderer(item.Kind) && !IsRibbonRenderer(item.Kind) && !ParticleEmission.IsStage(item.Kind) &&
                        Name(item.Kind) != "CpuParticleInputMaterial" &&
                        item.Kind != GraphNodeKind.Comment && item.Kind != GraphLayers.ParticleTopologyKind) ||
                    !validContainerConnections)
                {
                    throw new InvalidDataException("CPU Particle requires exactly one Spawn stage and one Update stage; its graph holds renderers. Edit numeric/Signal work inside its stages.");
                }
            }
            if (IsStage(node.Kind) || IsRenderer(node.Kind) || Name(node.Kind) == "CpuParticleInputMaterial")
            {
                if (parent is null || !IsContainer(parent.Value))
                {
                    throw new InvalidDataException("CPU Particle stages, Sprite Draw, and Particle Input Material must be directly inside CpuParticle.");
                }
            }
            if (IsStageOnly(node.Kind) && stageContext is null && (parent is null || !IsStage(parent.Value)))
            {
                throw new InvalidDataException($"'{node.Name}' is only valid directly inside a CPU Spawn/Update stage.");
            }
            if ((IsBoundary(node.Kind) && Name(node.Kind) != "CpuParticleInputMaterial" || Name(node.Kind) == "CpuParticleStageEvent") &&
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
                    IsStage(node.Kind) ? node.Kind : stageContext);
            }
        }
    }
}
