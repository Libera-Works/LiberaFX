using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Compilation;

// Private fixture/adapter path. This is not the Trail/Chain authoring contract.
internal static partial class CpuRibbonPackage
{
    internal sealed record Descriptor(Guid SystemId, Guid RendererId, Guid MaterialResourceId,
        Guid ProjectId, uint Relation, double WidthScale, string Engine, string BindingFormat, string MaterialBinding,
        string? MaterialContract = null, bool Cross = false, FCurveSnapshot? WidthCurve = null,
        CpuRibbonWidthWave? WidthWave = null, CpuRibbonTrailSettings? TrailSettings = null,
        Guid SpriteRendererId = default, byte[]? SpriteScene = null, Guid TemplateContainerId = default,
        CpuTopologySpatialSettings? SpatialSettings = null,
        CpuTopologyShortestPathSettings? ShortestPathSettings = null,
        CpuTopologyNeighborPropagationSettings? NeighborPropagationSettings = null,
        int[]? MaterialCustomSlots = null);

    // Explicit Ribbon + Sprite selection for one root CPU system (LFRD 16).
    // SpriteMaterialId is the Sprite's own root Engine Material, or null for
    // the builtin CPU Sprite material. Settings is the Ribbon's own shape
    // (Chain/Trail, Single/Cross, profile, wave); the Sprite never reads it.
    internal sealed record SharedSpriteSelection(GraphSnapshot RibbonGraph, GraphSnapshot SpriteGraph,
        Guid MaterialId, int Capacity, double Width, Guid? SpriteMaterialId = null,
        ParticleTopologySettings? Settings = null);

    private sealed record SharedSprite(Guid RendererId, byte[] Scene, byte[] CpuPrograms);

    internal const int SharedSpriteSceneMaxBytes = 4096;
    internal const int SharedSpriteMaxCapacity = 256;

    internal const string LegacyMaterialContract = "cpu-ribbon-translucent-vertex-rgba-uv-v1";
    internal const string DirectMaterialContract = "unreal.cpu-unlit-translucent-rgba-uv0-v1";
    internal const string ProceduralMaterialContract = "unreal.cpu-procedural-material-v1";
    internal const string ColorDiagnosticContract = "unreal.cpu-pie-vertex-color-diagnostic-v1";
    internal const string UnityColorDiagnosticContract = "unity.cpu-vertex-color-diagnostic-v1";
    internal const string GodotColorDiagnosticContract = "godot.cpu-vertex-color-diagnostic-v1";

    private enum Profile { Legacy, DirectMaterial, ColorDiagnostic, CrossMaterial, CrossDiagnostic, WidthMaterial, WidthDiagnostic, WaveMaterial, WaveDiagnostic, TrailMaterial, TrailDiagnostic, EngineColorDiagnostic, SharedSpriteMaterial, ChildMaterial }

    private static readonly byte[] EmptyScene = """{"type":"render_config","programSequence":0,"nodes":[]}"""u8.ToArray();
    private static readonly byte[] EmptyGpu = """{"version":4,"programs":[]}"""u8.ToArray();
    private static readonly UTF8Encoding Utf8 = new(false, true);
    private const int MaxPackage = 512 * 1024 * 1024;
    private const int MaxBlob = 256 * 1024 * 1024;

    internal static (byte[] Package, byte[] Manifest) CompileDelivery(GraphSnapshot graph, ResourceIdentityResolver resolver,
        Guid systemId, Guid rendererId, uint relation, double widthScale) =>
        CompileDeliveryCore(graph, resolver, systemId, rendererId, relation, widthScale, Profile.Legacy);

    internal static (byte[] Package, byte[] Manifest) CompileDirectMaterialDelivery(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, Guid rendererId, uint relation, double widthScale) =>
        CompileDeliveryCore(graph, resolver, systemId, rendererId, relation, widthScale, Profile.DirectMaterial);

    private static bool IsSupportedRibbonMaterial(GraphNodeSnapshot node) =>
        GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineMaterial" ||
        ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial";

    private static bool IsProceduralMaterial(GraphSnapshot graph, Guid materialId) =>
        graph.Nodes.Any(node => node.Id == materialId && ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial") ||
        graph.Nodes.Any(node => node.ChildGraph is { } child && IsProceduralMaterial(child, materialId));

    private static GraphNodeSnapshot? FindRendererNode(GraphSnapshot graph, Guid systemId, Guid rendererId)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Id == systemId && CpuParticleSchema.IsContainer(node.Kind) && node.ChildGraph is { } child)
                return child.Nodes.FirstOrDefault(r => r.Id == rendererId && CpuParticleSchema.IsRenderer(r.Kind));
            if (node.ChildGraph is { } nested && FindRendererNode(nested, systemId, rendererId) is { } found)
                return found;
        }
        return null;
    }

    private static (string MaterialBinding, string Contract, int[]? CustomSlots, byte[] RootRenderConfig) ResolveRibbonMaterial(
        GraphSnapshot graph, ResourceIdentityResolver resolver, Guid systemId, Guid rendererId, Guid materialId,
        byte[] rootRenderConfig, Profile profile, string expectedFormat, params Guid[] scope)
    {
        if (IsProceduralMaterial(graph, materialId))
        {
            var rendererNode = FindRendererNode(graph, systemId, rendererId)
                ?? throw new InvalidDataException("CPU Ribbon renderer not found.");
            var bindings = ParticleMaterialBindings.Read(rendererNode.Parameters);
            var sceneObj = System.Text.Json.Nodes.JsonNode.Parse(rootRenderConfig)?.AsObject()
                ?? throw new InvalidDataException("Missing CPU Ribbon render configuration.");
            var customSlots = new List<int>();
            var specializedId = ParticleMaterialRenderCompilation.Specialize(
                sceneObj, materialId, rendererId, null, bindings, customSlots: customSlots);
            sceneObj.Remove("cpuParticles");
            sceneObj.Remove("cpuParticleVersion");
            var updatedScene = JsonSerializer.SerializeToUtf8Bytes(sceneObj);
            var slotsArray = customSlots.Count > 0 ? customSlots.Take(16).ToArray() : new int[16];
            if (slotsArray.Length < 16)
            {
                var padded = new int[16];
                for (var i = 0; i < 16; ++i) padded[i] = i < slotsArray.Length ? slotsArray[i] : i;
                slotsArray = padded;
            }
            return (specializedId.ToString("D"), ProceduralMaterialContract, slotsArray, updatedScene);
        }
        var context = new ResourceIdentityRenderContext(resolver, requireMappings: true, graph: graph);
        var bindingPath = scope.Length == 0
            ? context.ResolvePath(materialId, "material:0", "material", "")
            : context.ResolvePath(materialId, "material:0", "material", "", scope);
        var contract = profile switch
        {
            Profile.Legacy => LegacyMaterialContract,
            Profile.DirectMaterial or Profile.CrossMaterial or Profile.WidthMaterial or Profile.WaveMaterial or Profile.TrailMaterial or Profile.SharedSpriteMaterial or Profile.ChildMaterial => DirectMaterialContract,
            Profile.ColorDiagnostic or Profile.CrossDiagnostic or Profile.WidthDiagnostic or Profile.WaveDiagnostic or Profile.TrailDiagnostic => ColorDiagnosticContract,
            Profile.EngineColorDiagnostic when resolver.Project.Engine == "Unity" => UnityColorDiagnosticContract,
            Profile.EngineColorDiagnostic when resolver.Project.Engine == "Godot" => GodotColorDiagnosticContract,
            _ => throw new InvalidDataException("Unknown private CPU Ribbon profile.")
        };
        return (bindingPath, contract, null, rootRenderConfig);
    }

    internal static bool HasAuthoredMaterialSource(ParticleTopologySettings? settings) =>
        settings is { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or
            ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or
            ParticleTopology.TrailVersion or ParticleTopology.SpatialVersion or
            ParticleTopology.ShortestPathVersion or ParticleTopology.NeighborPropagationVersion };

    internal static (byte[] Package, byte[] Manifest) CompileColorDiagnosticDelivery(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, Guid rendererId)
    {
        var (sanitized, settings) = RemoveAuthoredDiagnostic(graph, systemId);
        return CompileDeliveryCore(sanitized, resolver, systemId, rendererId, 1, settings.Width,
            settings.Version == ParticleTopology.TrailVersion ? Profile.TrailDiagnostic :
            settings.Version == ParticleTopology.WidthWaveVersion ? Profile.WaveDiagnostic :
            settings.Version == ParticleTopology.WidthProfileVersion ? Profile.WidthDiagnostic :
            settings.Ribbon == ParticleRibbonMode.Cross ? Profile.CrossDiagnostic : Profile.ColorDiagnostic,
            settings.Ribbon == ParticleRibbonMode.Cross, settings.WidthCurve, settings.WidthWave, settings.TrailSettings);
    }

    internal static (byte[] Package, byte[] Manifest) CompileAuthoredMaterialDelivery(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, Guid rendererId)
    {
        var (sanitized, settings) = RemoveAuthoredDiagnostic(graph, systemId);
        return CompileDeliveryCore(sanitized, resolver, systemId, rendererId, 1, settings.Width,
            settings.Version == ParticleTopology.TrailVersion ? Profile.TrailMaterial :
            settings.Version == ParticleTopology.WidthWaveVersion ? Profile.WaveMaterial :
            settings.Version == ParticleTopology.WidthProfileVersion ? Profile.WidthMaterial :
            settings.Ribbon == ParticleRibbonMode.Cross ? Profile.CrossMaterial : Profile.DirectMaterial,
            settings.Ribbon == ParticleRibbonMode.Cross, settings.WidthCurve, settings.WidthWave, settings.TrailSettings,
            spatialSettings: settings.SpatialSettings, shortestPathSettings: settings.ShortestPathSettings,
            neighborPropagationSettings: settings.NeighborPropagationSettings);
    }

    internal static (byte[] Package, byte[] Manifest) CompileEngineColorDiagnosticDelivery(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, Guid rendererId)
    {
        var (sanitized, settings) = RemoveAuthoredDiagnostic(graph, systemId);
        return CompileDeliveryCore(sanitized, resolver, systemId, rendererId, 1, settings.Width,
            Profile.EngineColorDiagnostic, settings.Ribbon == ParticleRibbonMode.Cross,
            settings.WidthCurve, settings.WidthWave, settings.TrailSettings);
    }

    // Experimental Unreal artifact: one Ribbon (Chain or Trail, Single/Cross,
    // optional width profile and wave) and one billboard Sprite
    // (builtin:white texture) drawn from the same root CPU particles.
    // Both renderer UUIDs are explicit author choices; nothing is inferred from
    // wiring. The Sprite uses the builtin CPU Sprite material, or its own
    // Engine Material connected to its own material input on the CPU system.
    internal static SharedSpriteSelection ValidateSharedSpriteGraph(GraphSnapshot graph, Guid systemId,
        Guid ribbonRendererId, Guid spriteRendererId)
    {
        if (ribbonRendererId == Guid.Empty || spriteRendererId == Guid.Empty)
            throw new InvalidDataException("Select both the Ribbon renderer and the Sprite renderer explicitly.");
        if (ribbonRendererId == spriteRendererId)
            throw new InvalidDataException("The Ribbon renderer and the Sprite renderer must be different Sprite Draw nodes.");
        var (sanitized, settings) = RemoveAuthoredDiagnostic(graph, systemId);
        var system = sanitized.Nodes.SingleOrDefault(node => node.Id == systemId);
        if (system?.ChildGraph is not { } child)
            throw new InvalidDataException("Ribbon + Sprite requires the selected root CPU system.");
        var (spriteEdges, spriteBoundaryId, spriteMaterialEdge) =
            ValidateSpriteRole(sanitized, system, ribbonRendererId, spriteRendererId);
        var spriteMaterialId = spriteMaterialEdge?.SourceNodeId;
        var ribbonGraph = sanitized with
        {
            Nodes = sanitized.Nodes.Where(node => node.Id != spriteMaterialId).Select(node => node.Id == systemId
                ? node with
                {
                    ChildGraph = child with
                    {
                        Nodes = child.Nodes.Where(item => item.Id != spriteRendererId && item.Id != spriteBoundaryId).ToArray(),
                        Connections = child.Connections.Except(spriteEdges).ToArray()
                    }
                }
                : node).ToArray(),
            Connections = sanitized.Connections.Where(edge => edge != spriteMaterialEdge).ToArray()
        };
        var materialId = ValidateGraphProfile(ribbonGraph, systemId, ribbonRendererId);
        if (spriteMaterialId == materialId)
            throw new InvalidDataException("The Sprite and the Ribbon need separate Engine Material nodes.");
        var inputId = child.Connections.Single(edge => edge.TargetNodeId == ribbonRendererId &&
            edge.TargetPortId == "material").SourceNodeId;
        // The builtin Sprite drops its empty boundary (unchanged LFRD 16 white
        // scene); a custom Sprite keeps exactly its boundary and material edge.
        var spriteChild = child with
        {
            Nodes = child.Nodes.Where(item => item.Id != ribbonRendererId && item.Id != inputId &&
                (spriteMaterialEdge is not null || item.Id != spriteBoundaryId)).ToArray(),
            Connections = spriteMaterialEdge is null ? [] : spriteEdges
        };
        var spriteGraph = sanitized with
        {
            Nodes = spriteMaterialEdge is null
                ? [system with { ChildGraph = spriteChild }]
                : [system with { ChildGraph = spriteChild },
                    sanitized.Nodes.Single(node => node.Id == spriteMaterialId)],
            Connections = spriteMaterialEdge is null ? [] : [spriteMaterialEdge],
            ResourceIdentities = null
        };
        var capacity = SharedSpriteCapacity(system);
        return new(ribbonGraph, spriteGraph, materialId, capacity, settings.Width, spriteMaterialId, settings);
    }

    // Shared by root LFRD 16 and Spawnable LFRD 17: the two explicitly
    // selected Sprite Draws directly inside the system, and the Sprite's own
    // material boundary/Engine Material in the system's own graph scope.
    private static (GraphConnectionSnapshot[] SpriteEdges, Guid? BoundaryId, GraphConnectionSnapshot? MaterialEdge)
        ValidateSpriteRole(GraphSnapshot scope, GraphNodeSnapshot system, Guid ribbonRendererId, Guid spriteRendererId)
    {
        var systemId = system.Id;
        var child = system.ChildGraph ?? throw new InvalidDataException("Ribbon + Sprite requires the selected CPU system.");
        var sanitized = scope;
        var renderers = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
        if (renderers.Length != 2 ||
            renderers.Any(node => CpuParticleSchema.Name(node.Kind) != "CpuParticleSpriteDraw"))
            throw new InvalidDataException("Ribbon + Sprite requires exactly two Sprite Draw renderers in the selected system.");
        if (renderers.All(node => node.Id != ribbonRendererId))
            throw new InvalidDataException("The selected Ribbon renderer is not a Sprite Draw directly inside the selected system.");
        if (renderers.All(node => node.Id != spriteRendererId))
            throw new InvalidDataException("The selected Sprite renderer is not a Sprite Draw directly inside the selected system.");
        // Adding a renderer in the Flow view creates its own material boundary.
        // It must be exclusively the Sprite's. An empty parent pin keeps the
        // builtin CPU Sprite material; otherwise the pin must be fed by one
        // Engine Material used by nothing else, never the Ribbon's material.
        var spriteEdges = child.Connections.Where(edge =>
            edge.TargetNodeId == spriteRendererId || edge.SourceNodeId == spriteRendererId).ToArray();
        var spriteBoundaryId = (Guid?)null;
        var spriteMaterialEdge = (GraphConnectionSnapshot?)null;
        if (spriteEdges.Length > 1 ||
            spriteEdges.Length == 1 && (spriteEdges[0].TargetNodeId != spriteRendererId ||
                spriteEdges[0].TargetPortId != "material" || spriteEdges[0].SourcePortId != "value"))
            throw new InvalidDataException("The selected Sprite renderer may only use its own material input.");
        if (spriteEdges.Length == 1)
        {
            var boundaryId = spriteEdges[0].SourceNodeId;
            var boundaryPort = CpuParticleSchema.PortId(boundaryId);
            if (child.Nodes.SingleOrDefault(node => node.Id == boundaryId) is not { } boundary ||
                CpuParticleSchema.Name(boundary.Kind) != "CpuParticleInputMaterial" ||
                child.Connections.Count(edge => edge.SourceNodeId == boundaryId || edge.TargetNodeId == boundaryId) != 1 ||
                system.Parameters?.Any(parameter => parameter.Id == boundaryPort) == true)
                throw new InvalidDataException("The selected Sprite renderer's material input must be its own and must not store a value on the CPU system.");
            var parentEdges = sanitized.Connections.Where(edge =>
                edge.TargetNodeId == systemId && edge.TargetPortId == boundaryPort).ToArray();
            if (parentEdges.Length > 1)
                throw new InvalidDataException("The Sprite's material input on the CPU system accepts one Engine Material.");
            if (parentEdges.Length == 1)
            {
                var sourceId = parentEdges[0].SourceNodeId;
                if (parentEdges[0].SourcePortId != "value" ||
                    sanitized.Nodes.SingleOrDefault(node => node.Id == sourceId) is not { } source ||
                    !IsSupportedRibbonMaterial(source) ||
                    source.GroupAsset is not null || source.ChildGraph is not null ||
                    sanitized.Connections.Count(edge => edge.SourceNodeId == sourceId || edge.TargetNodeId == sourceId) != 1)
                    throw new InvalidDataException("The Sprite material must be its own Engine Material, connected only to the Sprite's material input and without driven parameters.");
                spriteMaterialEdge = parentEdges[0];
            }
            spriteBoundaryId = boundaryId;
        }
        return (spriteEdges, spriteBoundaryId, spriteMaterialEdge);
    }

    private static int SharedSpriteCapacity(GraphNodeSnapshot system)
    {
        var capacityParameter = system.Parameters?.SingleOrDefault(parameter => parameter.Id == "capacity");
        var capacity = capacityParameter is null
            ? 1024 : capacityParameter.Value.ValueKind == JsonValueKind.Number &&
                capacityParameter.Value.TryGetInt32(out var count) ? count : 0;
        if (capacity is < 1 or > SharedSpriteMaxCapacity)
            throw new InvalidDataException($"Ribbon + Sprite requires the CPU system capacity 1..{SharedSpriteMaxCapacity}.");
        return capacity;
    }

    internal static (byte[] Package, byte[] Manifest) CompileSharedSpriteDelivery(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, Guid ribbonRendererId, Guid spriteRendererId)
    {
        ArgumentNullException.ThrowIfNull(resolver);
        var selection = ValidateSharedSpriteGraph(graph, systemId, ribbonRendererId, spriteRendererId);
        var expectedSpriteMaterial = (string?)null;
        var spritePackage = (SpawnableGroupPackage?)null;
        if (selection.SpriteMaterialId is { } spriteMaterialId)
        {
            // Same explicit project mapping rules as the Ribbon material: one
            // root material:0 use, no parameter overrides, Unreal object path.
            var uses = resolver.Document.Uses.Where(use => use.NodeId == spriteMaterialId).ToArray();
            if (resolver.Project.Engine != "Unreal" || uses.Length != 1 || uses[0].Location != "material:0" ||
                uses[0].ResourceId == Guid.Empty || !ResourceIdentityScope.Equal(uses[0].InstancePath, null) ||
                resolver.Document.ParameterUses.Any(use => use.NodeId == spriteMaterialId))
                throw new InvalidDataException("The Sprite's Engine Material needs one explicit project material mapping without parameter overrides.");
            var context = new ResourceIdentityRenderContext(resolver, requireMappings: true, graph: selection.SpriteGraph);
            expectedSpriteMaterial = context.ResolvePath(spriteMaterialId, "material:0", "material", "");
            if (!expectedSpriteMaterial.StartsWith("/Game/", StringComparison.Ordinal) &&
                !expectedSpriteMaterial.StartsWith("/Engine/", StringComparison.Ordinal))
                throw new InvalidDataException("The Sprite material mapping must be an Unreal object path.");
            spritePackage = SpawnableGroupPackage.Compile(selection.SpriteGraph, resourceContext: context);
        }
        else
        {
            spritePackage = SpawnableGroupPackage.Compile(selection.SpriteGraph);
        }
        if (spritePackage.Templates.Count != 0 || spritePackage.RootGpuContainers.Count != 0 ||
            spritePackage.GameIoPorts.Count != 0 || !IsEmptyParent(spritePackage.ParentBytecode))
            throw new InvalidDataException("Ribbon + Sprite does not support child, GPU or Game I/O scopes.");
        var root = System.Text.Json.Nodes.JsonNode.Parse(spritePackage.RootRenderConfiguration)?.AsObject()
            ?? throw new InvalidDataException("Missing Sprite scene.");
        if (root["cpuParticles"] is not System.Text.Json.Nodes.JsonArray { Count: 1 } draws ||
            draws[0] is not System.Text.Json.Nodes.JsonObject draw ||
            !Guid.TryParse(draw["nodeId"]?.GetValue<string>(), out var sceneSystemId) || sceneSystemId != systemId)
            throw new InvalidDataException("The Sprite scene does not match the selected CPU system.");
        draw["rendererId"] = spriteRendererId.ToString("D");
        root["cpuParticleVersion"] = 7;
        var scene = JsonSerializer.SerializeToUtf8Bytes(root);
        var sceneMaterial = ValidateSharedSpriteScene(scene, systemId, spriteRendererId);
        if (sceneMaterial != expectedSpriteMaterial)
            throw new InvalidDataException("The compiled Sprite material differs from its explicit mapping.");
        var settings = selection.Settings ?? throw new InvalidDataException("Ribbon + Sprite requires the Ribbon settings.");
        return CompileDeliveryCore(selection.RibbonGraph, resolver, systemId, ribbonRendererId, 1, selection.Width,
            Profile.SharedSpriteMaterial, settings.Ribbon == ParticleRibbonMode.Cross, settings.WidthCurve,
            settings.WidthWave, settings.TrailSettings, new(spriteRendererId, scene, spritePackage.CpuPrograms),
            settings.SpatialSettings, settings.ShortestPathSettings, settings.NeighborPropagationSettings);
    }

    internal static void SaveSharedSpriteDelivery(string path, GraphSnapshot graph, ResourceIdentityResolver resolver,
        Guid systemId, Guid ribbonRendererId, Guid spriteRendererId)
    {
        var (package, manifest) = CompileSharedSpriteDelivery(graph, resolver, systemId, ribbonRendererId, spriteRendererId);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }

    // Returns the Sprite's slot-0 material object path, or null for the builtin
    // CPU Sprite material. Texture and per-draw material inputs are rejected:
    // Unreal CPU Sprites do not apply them, so they would be silently lost.
    private static string? ValidateSharedSpriteScene(byte[] scene, Guid systemId, Guid spriteRendererId)
    {
        if (scene.Length is < 1 or > SharedSpriteSceneMaxBytes)
            throw new InvalidDataException("The Ribbon + Sprite scene exceeds its size limit.");
        try
        {
            _ = Utf8.GetString(scene);
            using var document = JsonDocument.Parse(scene);
            var path = (string?)null;
            var whiteScene = scene;
            if (document.RootElement.ValueKind == JsonValueKind.Object &&
                document.RootElement.TryGetProperty("cpuParticles", out var draws) &&
                draws.ValueKind == JsonValueKind.Array && draws.GetArrayLength() == 1 &&
                draws[0].ValueKind == JsonValueKind.Object && draws[0].TryGetProperty("materials", out var materials))
            {
                if (materials.ValueKind != JsonValueKind.Array || materials.GetArrayLength() != 1 ||
                    materials[0].ValueKind != JsonValueKind.Object ||
                    materials[0].EnumerateObject().Select(property => property.Name).ToArray() is not
                        (["slot", "path"] or ["path", "slot"]) ||
                    materials[0].GetProperty("slot").GetInt32() != 0 ||
                    materials[0].GetProperty("path").GetString() is not { Length: > 0 } materialPath ||
                    !materialPath.StartsWith("/Game/", StringComparison.Ordinal) &&
                    !materialPath.StartsWith("/Engine/", StringComparison.Ordinal))
                    throw new InvalidDataException("The Ribbon + Sprite scene requires one Unreal material at slot zero.");
                EngineAssetPath.Validate(materialPath);
                // Duplicate keys make JsonObject throw, so nothing is collapsed.
                var node = System.Text.Json.Nodes.JsonNode.Parse(scene)!.AsObject();
                node["cpuParticles"]![0]!.AsObject().Remove("materials");
                whiteScene = JsonSerializer.SerializeToUtf8Bytes(node);
                path = materialPath;
            }
            // The unchanged strict validator rejects any other key, including
            // textures and inputs, a non-white texture and animation.
            CpuSpriteTopologyPackage.ValidateWhiteSpriteScene(whiteScene, systemId, spriteRendererId);
            return path;
        }
        catch (Exception ex) when (ex is JsonException or KeyNotFoundException or InvalidOperationException or
            FormatException or DecoderFallbackException or ArgumentException or IndexOutOfRangeException)
        {
            throw new InvalidDataException("Malformed Ribbon + Sprite scene.", ex);
        }
    }

    internal static Guid ValidateAuthoredMaterialGraph(GraphSnapshot graph, Guid systemId, Guid rendererId)
    {
        var (sanitized, _) = RemoveAuthoredDiagnostic(graph, systemId);
        return ValidateGraphProfile(sanitized, systemId, rendererId);
    }

    internal static Guid ValidateDiagnosticGraph(GraphSnapshot graph, Guid systemId, Guid rendererId)
    {
        var (sanitized, _) = RemoveAuthoredDiagnostic(graph, systemId);
        return ValidateGraphProfile(sanitized, systemId, rendererId);
    }

    private static (GraphSnapshot Sanitized, ParticleTopologySettings Settings) RemoveAuthoredDiagnostic(GraphSnapshot graph, Guid systemId)
    {
        ArgumentNullException.ThrowIfNull(graph);
        GraphValidator.ValidateDocument(graph);
        var drafts = ParticleTopology.DescribeDrafts(graph);
        if (drafts.Count != 1 || drafts[0].NodeId != systemId || drafts[0].ContainerPath.Count != 0 ||
            drafts[0].Backend != ParticleTopologyBackend.CPU ||
            drafts[0].Settings is not { } settings ||
            settings is not ({ Version: ParticleTopology.DiagnosticVersion, Ribbon: ParticleRibbonMode.Single } or
                { Version: ParticleTopology.CrossDiagnosticVersion, Ribbon: ParticleRibbonMode.Cross } or
                { Version: ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion } or
                { Version: ParticleTopology.TrailVersion, Topology: ParticleTopologyMode.Trail }))
            throw new InvalidDataException("Enable the root CPU sequential Ribbon diagnostic before creating its package.");
        var sanitized = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == systemId
                ? node with { Parameters = node.Parameters?.Where(parameter =>
                    parameter.Id != ParticleTopology.ParameterId).ToArray() }
                : node).ToArray()
        };
        return (sanitized, settings);
    }

    private static (byte[] Package, byte[] Manifest) CompileDeliveryCore(GraphSnapshot graph, ResourceIdentityResolver resolver,
        Guid systemId, Guid rendererId, uint relation, double widthScale, Profile profile,
        bool cross = false, FCurveSnapshot? widthCurve = null, CpuRibbonWidthWave? widthWave = null,
        CpuRibbonTrailSettings? trailSettings = null, SharedSprite? shared = null,
        CpuTopologySpatialSettings? spatialSettings = null,
        CpuTopologyShortestPathSettings? shortestPathSettings = null,
        CpuTopologyNeighborPropagationSettings? neighborPropagationSettings = null)
    {
        ArgumentNullException.ThrowIfNull(graph);
        if ((profile == Profile.SharedSpriteMaterial) != (shared is not null))
            throw new InvalidDataException("Ribbon + Sprite requires its explicit Sprite renderer.");
        ArgumentNullException.ThrowIfNull(resolver);
        graph = ParticleEmission.StaticCpuExport(graph);
        var materialId = ValidateGraphProfile(graph, systemId, rendererId);
        var engineDiagnostic = profile == Profile.EngineColorDiagnostic;
        if ((engineDiagnostic ? resolver.Project.Engine is not ("Unity" or "Godot") : resolver.Project.Engine != "Unreal") ||
            resolver.Project.ProjectId == Guid.Empty ||
            relation == 0 || !double.IsFinite(widthScale) || widthScale < 0 || widthScale > 10000)
            throw new InvalidDataException("Unsupported private CPU Ribbon settings or target.");
        if (graph.ResourceIdentities is { } identities && !ResourceIdentityStore.ContentEquals(identities, resolver.Document))
            throw new InvalidDataException("Private CPU Ribbon resource snapshot differs from the graph.");
        var isProc = IsProceduralMaterial(graph, materialId);
        var expectedFormat = resolver.Project.Engine switch
        {
            "Unity" when engineDiagnostic => "unity.asset-guid-local-id.v1",
            "Godot" when engineDiagnostic => "godot.res-path.v1",
            _ => "unreal.object-path"
        };
        PrivateRibbonResourceDelivery.Material? delivery = null;
        if (!isProc)
        {
            delivery = PrivateRibbonResourceDelivery.ResolveRootMaterial(resolver, materialId);
            if (delivery.Binding is not { } b || b.Format != expectedFormat)
                throw new InvalidDataException("Private CPU Ribbon material binding is unavailable or unsupported.");
        }
        var context = new ResourceIdentityRenderContext(resolver, requireMappings: true, graph: graph);
        var package = SpawnableGroupPackage.Compile(graph, resourceContext: context);
        if (package.Templates.Count != 0 || package.RootGpuContainers.Count != 0 ||
            package.DestroyRoutes.Count != 0 || package.SignalRoutes.Count != 0 || package.GameIoPorts.Count != 0 ||
            package.HasDeferredSignals || package.HasChildDeferredSignals || package.OnStartNodeId is not null ||
            package.OnDestroyNodeId is not null || (!isProc && !IsEmptyParent(package.ParentBytecode)) ||
            package.RootGpuPrograms.Length != 0 && !package.RootGpuPrograms.AsSpan().SequenceEqual(EmptyGpu))
            throw new InvalidDataException("Private CPU Ribbon does not support child or GPU scopes.");
        if (shared is not null && !package.CpuPrograms.AsSpan().SequenceEqual(shared.CpuPrograms))
            throw new InvalidDataException("Ribbon + Sprite renderers must read identical CPU particle programs.");
        var (resolvedBinding, resolvedContract, customSlots, updatedScene) = ResolveRibbonMaterial(
            graph, resolver, systemId, rendererId, materialId, package.RootRenderConfiguration, profile, expectedFormat);
        if (!isProc)
        {
            ValidateScene(package.RootRenderConfiguration, systemId, resolvedBinding);
        }
        var descriptor = new Descriptor(systemId, rendererId,
            isProc ? materialId : delivery!.Use.ResourceId, resolver.Project.ProjectId,
            relation, widthScale, resolver.Project.Engine,
            isProc ? "libera.procedural-material" : delivery!.Binding!.Format,
            resolvedBinding,
            profile == Profile.Legacy && !isProc ? null : resolvedContract,
            cross || profile is Profile.CrossMaterial or Profile.CrossDiagnostic, widthCurve, widthWave, trailSettings,
            shared?.RendererId ?? default, shared?.Scene, SpatialSettings: spatialSettings,
            ShortestPathSettings: shortestPathSettings,
            NeighborPropagationSettings: neighborPropagationSettings,
            MaterialCustomSlots: customSlots);
        var binary = Serialize(package with { RootRenderConfiguration = isProc ? updatedScene : EmptyScene }, descriptor);
        var manifest = isProc
            ? System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(new
            {
                version = 1,
                project = resolver.Project,
                packageSha256 = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(binary)).ToLowerInvariant(),
                materialContract = ProceduralMaterialContract,
                uses = new[] { new { nodeId = materialId, resourceId = materialId, kind = "proceduralMaterial" } }
            }, new System.Text.Json.JsonSerializerOptions(System.Text.Json.JsonSerializerDefaults.Web))
            : PrivateRibbonResourceDelivery.CreateManifest(binary, resolver.Project,
                systemId, rendererId, delivery!, descriptor.MaterialContract ?? LegacyMaterialContract);
        return (binary, manifest);
    }

    // Experimental Unreal LFRD 17: one CPU Chain Ribbon system directly inside
    // one Spawnable, which may itself be nested in other Spawnables. Every
    // live instance is a separate Core owner and journal; per-instance values
    // arrive through Capture/Live stage inputs. Ordinary Spawnable semantics
    // (nested Spawnables, destroy/signal routes, Delay, root On Destroy) are
    // kept; the Host retires every scope through the Ribbon barrier. Only the
    // Ribbon's Spawnable may simulate or draw. Chain or Trail, Single/Cross,
    // optional width profile and wave; each instance owns its Trail history
    // and samples wave with its own age (the root's semantics per instance).
    internal static (Guid RendererId, Guid MaterialNodeId) ValidateChildAuthoredMaterialGraph(GraphSnapshot rootSnapshot,
        Guid templateId, Guid systemId)
    {
        var (sanitized, _, path) = RemoveChildAuthoredSettings(rootSnapshot, templateId, systemId);
        return ValidateChildGraphProfile(sanitized, path, systemId);
    }

    internal static (byte[] Package, byte[] Manifest) CompileChildAuthoredMaterialDelivery(GraphSnapshot rootSnapshot,
        ResourceIdentityResolver resolver, Guid templateId, Guid systemId)
    {
        ArgumentNullException.ThrowIfNull(resolver);
        var (graph, settings, path) = RemoveChildAuthoredSettings(rootSnapshot, templateId, systemId);
        var (rendererId, materialId) = ValidateChildGraphProfile(graph, path, systemId);
        return CompileChildDeliveryCore(graph, settings, path, resolver, templateId, systemId, rendererId, materialId, null);
    }

    // Explicit Ribbon + Sprite selection for one CPU system inside a
    // Spawnable (LFRD 17 flags bit 3). Same author rules as root LFRD 16:
    // any Ribbon shape (Chain/Trail, Single/Cross, profile, wave); exactly two Sprite Draws,
    // both chosen explicitly; the Sprite uses the builtin CPU Sprite material
    // or its own Engine Material in the same Spawnable. The caller passes the
    // full root snapshot without renderer-role metadata.
    internal sealed record ChildSharedSpriteSelection(GraphSnapshot RibbonGraph, GraphSnapshot SpriteGraph,
        IReadOnlyList<Guid> Path, ParticleTopologySettings Settings, Guid MaterialId, int Capacity,
        Guid? SpriteMaterialId);

    internal static ChildSharedSpriteSelection ValidateChildSharedSpriteGraph(GraphSnapshot rootSnapshot,
        Guid templateId, Guid systemId, Guid ribbonRendererId, Guid spriteRendererId)
    {
        if (ribbonRendererId == Guid.Empty || spriteRendererId == Guid.Empty)
            throw new InvalidDataException("Select both the Ribbon renderer and the Sprite renderer explicitly.");
        if (ribbonRendererId == spriteRendererId)
            throw new InvalidDataException("The Ribbon renderer and the Sprite renderer must be different Sprite Draw nodes.");
        var (sanitized, settings, path) = RemoveChildAuthoredSettings(rootSnapshot, templateId, systemId);
        var scope = sanitized;
        foreach (var containerId in path)
        {
            scope = scope.Nodes.SingleOrDefault(node => node.Id == containerId)?.ChildGraph
                ?? throw new InvalidDataException("The CPU Ribbon's Spawnable may be nested only inside other Spawnables.");
        }
        if (scope.Nodes.SingleOrDefault(node => node.Id == systemId) is not { ChildGraph: { } child } system)
            throw new InvalidDataException("Ribbon + Sprite requires one CPU particle system directly inside its Spawnable.");
        var (spriteEdges, spriteBoundaryId, spriteMaterialEdge) =
            ValidateSpriteRole(scope, system, ribbonRendererId, spriteRendererId);
        var spriteMaterialId = spriteMaterialEdge?.SourceNodeId;
        var ribbonScope = scope with
        {
            Nodes = scope.Nodes.Where(node => node.Id != spriteMaterialId).Select(node => node.Id == systemId
                ? node with
                {
                    ChildGraph = child with
                    {
                        Nodes = child.Nodes.Where(item => item.Id != spriteRendererId && item.Id != spriteBoundaryId).ToArray(),
                        Connections = child.Connections.Except(spriteEdges).ToArray()
                    }
                }
                : node).ToArray(),
            Connections = scope.Connections.Where(edge => edge != spriteMaterialEdge).ToArray()
        };
        var ribbonGraph = ReplaceSpawnableScope(sanitized, path, 0, ribbonScope);
        var (rendererId, materialId) = ValidateChildGraphProfile(ribbonGraph, path, systemId);
        if (rendererId != ribbonRendererId)
            throw new InvalidDataException("The selected Ribbon renderer is not the Ribbon's Sprite Draw.");
        if (spriteMaterialId == materialId)
            throw new InvalidDataException("The Sprite and the Ribbon need separate Engine Material nodes.");
        // The Sprite graph keeps every Spawnable, route and value input of the
        // original (identical CPU programs); only the Ribbon renderer, its
        // material boundary and Engine Material are removed. The builtin
        // Sprite also drops its empty boundary, as in LFRD 16.
        var inputId = child.Connections.Single(edge => edge.TargetNodeId == ribbonRendererId &&
            edge.TargetPortId == "material").SourceNodeId;
        var inputPort = CpuParticleSchema.PortId(inputId);
        var droppedSpriteBoundary = spriteMaterialEdge is null ? spriteBoundaryId : null;
        var spriteScope = scope with
        {
            Nodes = scope.Nodes.Where(node => node.Id != materialId).Select(node => node.Id == systemId
                ? node with
                {
                    ChildGraph = child with
                    {
                        Nodes = child.Nodes.Where(item => item.Id != ribbonRendererId && item.Id != inputId &&
                            item.Id != droppedSpriteBoundary).ToArray(),
                        Connections = child.Connections.Where(edge =>
                            edge.TargetNodeId != ribbonRendererId && edge.SourceNodeId != ribbonRendererId &&
                            edge.SourceNodeId != inputId && edge.TargetNodeId != inputId &&
                            (droppedSpriteBoundary is null || !spriteEdges.Contains(edge))).ToArray()
                    }
                }
                : node).ToArray(),
            Connections = scope.Connections.Where(edge => edge.SourceNodeId != materialId &&
                !(edge.TargetNodeId == systemId && edge.TargetPortId == inputPort)).ToArray()
        };
        var spriteGraph = ReplaceSpawnableScope(sanitized, path, 0, spriteScope);
        return new(ribbonGraph, spriteGraph, path, settings, materialId, SharedSpriteCapacity(system), spriteMaterialId);
    }

    internal static (byte[] Package, byte[] Manifest) CompileChildSharedSpriteDelivery(GraphSnapshot rootSnapshot,
        ResourceIdentityResolver resolver, Guid templateId, Guid systemId, Guid ribbonRendererId, Guid spriteRendererId)
    {
        ArgumentNullException.ThrowIfNull(resolver);
        var selection = ValidateChildSharedSpriteGraph(rootSnapshot, templateId, systemId, ribbonRendererId, spriteRendererId);
        if (resolver.Project.Engine != "Unreal" || resolver.Project.ProjectId == Guid.Empty)
            throw new InvalidDataException("Spawnable Ribbon + Sprite is an experimental Unreal export.");
        var scope = selection.Path.ToArray();
        var expectedSpriteMaterial = (string?)null;
        var context = new ResourceIdentityRenderContext(resolver, requireMappings: true, graph: selection.SpriteGraph);
        if (selection.SpriteMaterialId is { } spriteMaterialId)
        {
            // Same explicit mapping rules as the Ribbon material: one use at
            // the full Spawnable instance path, no parameter overrides.
            _ = PrivateRibbonResourceDelivery.ResolveScopedMaterial(resolver, spriteMaterialId, scope);
            expectedSpriteMaterial = context.ResolvePath(spriteMaterialId, "material:0", "material", "", scope);
            if (!expectedSpriteMaterial.StartsWith("/Game/", StringComparison.Ordinal) &&
                !expectedSpriteMaterial.StartsWith("/Engine/", StringComparison.Ordinal))
                throw new InvalidDataException("The Sprite material mapping must be an Unreal object path.");
        }
        var spritePackage = SpawnableGroupPackage.Compile(selection.SpriteGraph, resourceContext: context);
        if (spritePackage.Templates.Count(item => item.ContainerId == templateId) != 1)
            throw new InvalidDataException("The Sprite scene does not match the Ribbon's Spawnable.");
        var spriteTemplate = spritePackage.Templates.Single(item => item.ContainerId == templateId);
        var root = System.Text.Json.Nodes.JsonNode.Parse(spriteTemplate.RenderConfiguration)?.AsObject()
            ?? throw new InvalidDataException("Missing Sprite scene.");
        if (root["cpuParticles"] is not System.Text.Json.Nodes.JsonArray { Count: 1 } draws ||
            draws[0] is not System.Text.Json.Nodes.JsonObject draw ||
            !Guid.TryParse(draw["nodeId"]?.GetValue<string>(), out var sceneSystemId) || sceneSystemId != systemId)
            throw new InvalidDataException("The Sprite scene does not match the selected CPU system.");
        draw["rendererId"] = spriteRendererId.ToString("D");
        root["cpuParticleVersion"] = 7;
        var scene = JsonSerializer.SerializeToUtf8Bytes(root);
        var sceneMaterial = ValidateSharedSpriteScene(scene, systemId, spriteRendererId);
        if (sceneMaterial != expectedSpriteMaterial)
            throw new InvalidDataException("The compiled Sprite material differs from its explicit mapping.");
        return CompileChildDeliveryCore(selection.RibbonGraph, selection.Settings, selection.Path, resolver,
            templateId, systemId, ribbonRendererId, selection.MaterialId,
            new(spriteRendererId, scene, spriteTemplate.CpuPrograms));
    }

    internal static void SaveChildSharedSpriteDelivery(string path, GraphSnapshot rootSnapshot,
        ResourceIdentityResolver resolver, Guid templateId, Guid systemId, Guid ribbonRendererId, Guid spriteRendererId)
    {
        var (package, manifest) = CompileChildSharedSpriteDelivery(rootSnapshot, resolver, templateId, systemId,
            ribbonRendererId, spriteRendererId);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }

    private static GraphSnapshot ReplaceSpawnableScope(GraphSnapshot graph, IReadOnlyList<Guid> path, int depth,
        GraphSnapshot replacement)
    {
        if (depth == path.Count)
            return replacement;
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == path[depth] && node.ChildGraph is { } child
                ? node with { ChildGraph = ReplaceSpawnableScope(child, path, depth + 1, replacement) }
                : node).ToArray()
        };
    }

    private static (byte[] Package, byte[] Manifest) CompileChildDeliveryCore(GraphSnapshot graph,
        ParticleTopologySettings settings, IReadOnlyList<Guid> path, ResourceIdentityResolver resolver,
        Guid templateId, Guid systemId, Guid rendererId, Guid materialId, SharedSprite? shared)
    {
        graph = ParticleEmission.StaticCpuExport(graph);
        if (resolver.Project.Engine != "Unreal" || resolver.Project.ProjectId == Guid.Empty ||
            !double.IsFinite(settings.Width) || settings.Width < 0 || settings.Width > 10000)
            throw new InvalidDataException("Spawnable CPU Ribbon is an experimental Unreal export; the target or width is unsupported.");
        if (graph.ResourceIdentities is { } identities && !ResourceIdentityStore.ContentEquals(identities, resolver.Document))
            throw new InvalidDataException("Spawnable CPU Ribbon resource snapshot differs from the graph.");
        // The material scope is the Spawnable chain from the root down to the
        // Ribbon's Spawnable, exactly as BuildScope nests resource contexts.
        var isProc = IsProceduralMaterial(graph, materialId);
        var scope = path.ToArray();
        PrivateRibbonResourceDelivery.Material? delivery = null;
        if (!isProc)
        {
            delivery = PrivateRibbonResourceDelivery.ResolveScopedMaterial(resolver, materialId, scope);
            if (delivery.Binding is not { } b || b.Format != "unreal.object-path")
                throw new InvalidDataException("Spawnable CPU Ribbon material binding is unavailable or unsupported.");
        }
        var context = new ResourceIdentityRenderContext(resolver, requireMappings: true, graph: graph);
        var package = SpawnableGroupPackage.Compile(graph, resourceContext: context);
        var parentId = path.Count > 1 ? path[^2] : (Guid?)null;
        if (package.Templates.Count(item => item.ContainerId == templateId) != 1 ||
            package.Templates.Single(item => item.ContainerId == templateId) is not { } template ||
            template.ParentContainerId != parentId ||
            package.CpuPrograms.Length != 0 || package.RootGpuContainers.Count != 0 ||
            package.RootGpuPrograms.Length != 0 && !package.RootGpuPrograms.AsSpan().SequenceEqual(EmptyGpu) ||
            package.GameIoPorts.Count != 0)
            throw new InvalidDataException("Spawnable CPU Ribbon supports one CPU system in one Spawnable and no root particles, GPU scopes or Game I/O.");
        if (shared is not null && !template.CpuPrograms.AsSpan().SequenceEqual(shared.CpuPrograms))
            throw new InvalidDataException("Ribbon + Sprite renderers must read identical CPU particle programs.");
        foreach (var item in package.Templates)
        {
            if (item.GpuContainers.Count != 0 ||
                item.GpuPrograms.Length != 0 && !item.GpuPrograms.AsSpan().SequenceEqual(EmptyGpu) ||
                item.ContainerId != templateId && item.CpuPrograms.Length != 0)
                throw new InvalidDataException("Spawnable CPU Ribbon cannot export because another Spawnable simulates GPU or CPU particles; only the Ribbon's Spawnable may hold particles.");
            if (item.ContainerId != templateId)
                ValidateNoRootRender(item.RenderConfiguration);
        }
        ValidateNoRootRender(package.RootRenderConfiguration);
        var (resolvedBinding, resolvedContract, customSlots, updatedScene) = ResolveRibbonMaterial(
            graph, resolver, systemId, rendererId, materialId, template.RenderConfiguration,
            Profile.ChildMaterial, "unreal.object-path", scope);
        if (!isProc)
        {
            ValidateScene(template.RenderConfiguration, systemId, resolvedBinding);
        }
        var descriptor = new Descriptor(systemId, rendererId,
            isProc ? materialId : delivery!.Use.ResourceId, resolver.Project.ProjectId,
            1, settings.Width, resolver.Project.Engine,
            isProc ? "libera.procedural-material" : delivery!.Binding!.Format,
            resolvedBinding, resolvedContract,
            settings.Ribbon == ParticleRibbonMode.Cross, settings.WidthCurve, settings.WidthWave,
            settings.TrailSettings, shared?.RendererId ?? default, shared?.Scene, templateId, settings.SpatialSettings,
            settings.ShortestPathSettings, settings.NeighborPropagationSettings, customSlots);
        var binary = Serialize(package with
        {
            RootRenderConfiguration = EmptyScene,
            Templates = package.Templates.Select(item => item with
            {
                RenderConfiguration = isProc && item.ContainerId == templateId ? updatedScene : EmptyScene
            }).ToArray()
        }, descriptor);
        var manifest = isProc
            ? System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(new
            {
                version = 1,
                project = resolver.Project,
                packageSha256 = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(binary)).ToLowerInvariant(),
                materialContract = ProceduralMaterialContract,
                uses = new[] { new { nodeId = materialId, resourceId = materialId, kind = "proceduralMaterial" } }
            }, new System.Text.Json.JsonSerializerOptions(System.Text.Json.JsonSerializerDefaults.Web))
            : PrivateRibbonResourceDelivery.CreateScopedManifest(binary, resolver.Project,
                systemId, rendererId, delivery!, DirectMaterialContract, scope);
        return (binary, manifest);
    }

    internal static void SaveChildAuthoredMaterialDelivery(string path, GraphSnapshot rootSnapshot,
        ResourceIdentityResolver resolver, Guid templateId, Guid systemId)
    {
        var (package, manifest) = CompileChildAuthoredMaterialDelivery(rootSnapshot, resolver, templateId, systemId);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }

    private static (GraphSnapshot Sanitized, ParticleTopologySettings Settings, IReadOnlyList<Guid> Path)
        RemoveChildAuthoredSettings(GraphSnapshot graph, Guid templateId, Guid systemId)
    {
        ArgumentNullException.ThrowIfNull(graph);
        GraphValidator.ValidateDocument(graph);
        var drafts = ParticleTopology.DescribeDrafts(graph);
        if (drafts.Count != 1 || drafts[0].NodeId != systemId || systemId == Guid.Empty ||
            drafts[0].ContainerPath.Count == 0 || drafts[0].ContainerPath[^1] != templateId ||
            drafts[0].Backend != ParticleTopologyBackend.CPU || !HasAuthoredMaterialSource(drafts[0].Settings))
            throw new InvalidDataException("Enable the CPU Ribbon on exactly one CPU particle system placed directly inside the selected Spawnable.");
        var path = drafts[0].ContainerPath.ToArray();
        var settings = drafts[0].Settings;
        GraphSnapshot Sanitize(GraphSnapshot scope, int depth)
        {
            if (depth == path.Length)
            {
                return scope with
                {
                    Nodes = scope.Nodes.Select(node => node.Id == systemId
                        ? node with { Parameters = node.Parameters?.Where(parameter =>
                            parameter.Id != ParticleTopology.ParameterId).ToArray() }
                        : node).ToArray()
                };
            }
            if (scope.Nodes.SingleOrDefault(node => node.Id == path[depth]) is not
                { GroupAsset: null, ChildGraph: { } child } container ||
                container.Kind != GraphNodeKind.SpawnableGroup)
                throw new InvalidDataException("The CPU Ribbon's Spawnable may be nested only inside other Spawnables (not groups or group assets).");
            return scope with
            {
                Nodes = scope.Nodes.Select(node => node.Id == container.Id
                    ? container with { ChildGraph = Sanitize(child, depth + 1) }
                    : node).ToArray()
            };
        }
        return (Sanitize(graph, 0), settings, path);
    }

    // Visits the root and every Spawnable scope (not particle systems).
    private static IEnumerable<(GraphSnapshot Scope, Guid? ContainerId)> SpawnableScopes(GraphSnapshot graph,
        Guid? containerId = null)
    {
        yield return (graph, containerId);
        foreach (var node in graph.Nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup &&
            node.ChildGraph is not null))
        {
            foreach (var nested in SpawnableScopes(node.ChildGraph!, node.Id))
                yield return nested;
        }
    }

    private static (Guid RendererId, Guid MaterialNodeId) ValidateChildGraphProfile(GraphSnapshot graph,
        IReadOnlyList<Guid> path, Guid systemId)
    {
        GraphValidator.ValidateDocument(graph);
        graph = ParticleEmission.StaticCpuExport(graph);
        ParticleTopology.RejectUnsupported(graph);
        if (ResourceIdentityExport.HasEmbeddedMetadata(graph))
            throw new InvalidDataException("Spawnable CPU Ribbon does not support embedded resource mappings.");
        if (path.Count == 0)
            throw new InvalidDataException("Spawnable CPU Ribbon requires its CPU system inside a Spawnable.");
        var templateId = path[^1];
        var child = default(GraphSnapshot);
        foreach (var (scope, containerId) in SpawnableScopes(graph))
        {
            // Other Spawnables may carry lifecycle, routes, Delay and nested
            // Spawnables, but nothing that simulates, draws or reaches Game I/O.
            if (scope.Nodes.Any(node => node.GroupAsset is not null ||
                    node.ChildGraph is not null && node.Kind != GraphNodeKind.SpawnableGroup &&
                    !(containerId == templateId && node.Id == systemId) ||
                    ParticleTopology.IsContainer(node.Kind) && !(containerId == templateId && node.Id == systemId)))
                throw new InvalidDataException("Spawnable CPU Ribbon allows only Spawnables as groups and only its one CPU system as a particle system; remove other groups, group assets and particle systems.");
            if (scope.Nodes.Any(node => GameIoSchema.IsNode(node.Kind)))
                throw new InvalidDataException("Spawnable CPU Ribbon does not support Game I/O; pass per-instance values through Spawnable inputs (Capture or Live).");
            if (containerId == templateId)
                child = scope;
        }
        var parent = graph;
        for (var depth = 0; depth < path.Count; ++depth)
        {
            if (parent.Nodes.SingleOrDefault(node => node.Id == path[depth]) is not
                { GroupAsset: null, ChildGraph: { } next } nextNode ||
                nextNode.Kind != GraphNodeKind.SpawnableGroup)
                throw new InvalidDataException("The CPU Ribbon's Spawnable may be nested only inside other Spawnables.");
            parent = next;
        }
        if (child is null || !ReferenceEquals(child, parent) ||
            child.Nodes.SingleOrDefault(node => node.Id == systemId) is not { ChildGraph: { } system } systemNode ||
            !CpuParticleSchema.IsContainer(systemNode.Kind) || systemNode.GroupAsset is not null)
            throw new InvalidDataException("Spawnable CPU Ribbon requires one CPU particle system directly inside its Spawnable.");
        var renderers = system.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
        if (renderers.Length != 1 || renderers[0].Id == Guid.Empty ||
            CpuParticleSchema.Name(renderers[0].Kind) != "CpuParticleSpriteDraw")
            throw new InvalidDataException("Spawnable CPU Ribbon requires exactly one Sprite Draw renderer in its CPU system.");
        var rendererId = renderers[0].Id;
        if (system.Nodes.Count != 4 || system.Connections.Count != 1 ||
            system.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial") != 1 ||
            system.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn") != 1 ||
            system.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate") != 1 ||
            system.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind)).Any(stage =>
                stage.ChildGraph is null || stage.ChildGraph.Nodes.Any(node =>
                    CpuParticleSchema.IsBoundary(node.Kind) && !IsChildValueInput(node.Kind) ||
                    GameIoSchema.IsNode(node.Kind) ||
                    node.ChildGraph is not null || node.GroupAsset is not null ||
                    !GraphNodeDefinition.Core.Any(definition => definition.Kind == node.Kind))))
            throw new InvalidDataException("Spawnable CPU Ribbon supports only Particle Input Float/Bool/Vector3/Vector4 as stage I/O; signal, mesh and output boundaries, particle events, nested scopes and project-defined stage nodes are not supported yet.");
        var valueInputs = system.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind))
            .SelectMany(stage => stage.ChildGraph!.Nodes.Where(node => IsChildValueInput(node.Kind)))
            .Select(node => CpuParticleSchema.PortId(node.Id)).ToHashSet(StringComparer.Ordinal);
        var materialEdge = system.Connections.Where(edge => edge.TargetNodeId == rendererId &&
            edge.TargetPortId == "material").ToArray();
        if (materialEdge.Length != 1 || materialEdge[0].SourcePortId != "value" ||
            system.Nodes.SingleOrDefault(node => node.Id == materialEdge[0].SourceNodeId) is not { } input ||
            CpuParticleSchema.Name(input.Kind) != "CpuParticleInputMaterial")
            throw new InvalidDataException("Spawnable CPU Ribbon requires an explicit material input.");
        // Capture/Live values reach the particles only as stage value inputs;
        // the source is evaluated in the owning Spawnable instance program.
        var materialPort = CpuParticleSchema.PortId(input.Id);
        var outer = child.Connections.Where(edge => edge.TargetNodeId == systemId || edge.SourceNodeId == systemId).ToArray();
        if (outer.Any(edge => edge.SourceNodeId == systemId || edge.TargetPortId is not string targetPort ||
                targetPort != materialPort && !valueInputs.Contains(targetPort)))
            throw new InvalidDataException("Spawnable CPU Ribbon accepts only its Engine Material and Particle Input value ports as system connections; system outputs, renderer references, emission, rate and signal inputs are not supported yet.");
        var materialEdges = outer.Where(edge => edge.TargetPortId == materialPort).ToArray();
        if (materialEdges.Length != 1 || materialEdges[0].SourcePortId != "value" ||
            child.Nodes.SingleOrDefault(node => node.Id == materialEdges[0].SourceNodeId) is not { } material ||
            !IsSupportedRibbonMaterial(material))
            throw new InvalidDataException("Spawnable CPU Ribbon requires an explicit Engine Material or Procedural Material inside the same Spawnable.");
        if (outer.Where(edge => edge.TargetPortId != materialPort).Any(edge =>
                child.Nodes.SingleOrDefault(node => node.Id == edge.SourceNodeId) is not { } source ||
                source.Id == systemId || ParticleTopology.IsContainer(source.Kind) ||
                !GraphNodeDefinition.Core.Any(definition => definition.Kind == source.Kind)))
            throw new InvalidDataException("Spawnable CPU Ribbon value inputs must come from built-in nodes in the same Spawnable, such as its Capture or Live inputs.");
        return (rendererId, material.Id);
    }

    private static bool IsChildValueInput(GraphNodeKind kind) => CpuParticleSchema.Name(kind) is
        "CpuParticleInputFloat" or "CpuParticleInputBool" or "CpuParticleInputVector3" or "CpuParticleInputVector4";

    // The root scene and every non-Ribbon template scene of LFRD 17 must not
    // draw anything (templates are compiled by the same BuildScope path); each
    // is replaced with
    // the canonical empty scene so the reader can verify it byte-for-byte.
    // Traced compiler output for a root that holds only the Spawnable:
    // RenderProgramBindings.CreateSceneForPackage emits type/programSequence 0/
    // nodes [] (GPU transform/emitter/burst/rate, procedural and generated
    // texture properties only when non-empty), and CpuParticleCompilation
    // .AddDraws appends cpuParticleVersion 1 with an empty cpuParticles list
    // because Contains() sees the child CPU system while CollectDraws skips
    // Spawnables. Anything else would be a renderer this export would discard,
    // so it is rejected instead of being replaced.
    private static void ValidateNoRootRender(byte[] scene)
    {
        using var document = JsonDocument.Parse(scene);
        var root = document.RootElement;
        var empty = root.ValueKind == JsonValueKind.Object &&
            root.EnumerateObject().All(property => property.Name is
                "type" or "programSequence" or "nodes" or "cpuParticles" or "cpuParticleVersion") &&
            root.TryGetProperty("type", out var type) && type.ValueKind == JsonValueKind.String &&
            type.GetString() == "render_config" &&
            root.TryGetProperty("programSequence", out var sequence) && sequence.ValueKind == JsonValueKind.Number &&
            sequence.TryGetInt64(out var sequenceValue) && sequenceValue == 0 &&
            root.TryGetProperty("nodes", out var nodes) && nodes.ValueKind == JsonValueKind.Array &&
            nodes.GetArrayLength() == 0;
        var particles = default(JsonElement);
        var version = default(JsonElement);
        var hasParticles = root.ValueKind == JsonValueKind.Object && root.TryGetProperty("cpuParticles", out particles);
        var hasVersion = root.ValueKind == JsonValueKind.Object && root.TryGetProperty("cpuParticleVersion", out version);
        if (empty && (hasParticles || hasVersion))
        {
            empty = hasParticles && hasVersion &&
                particles.ValueKind == JsonValueKind.Array && particles.GetArrayLength() == 0 &&
                version.ValueKind == JsonValueKind.Number && version.TryGetInt64(out var versionValue) && versionValue == 1;
        }
        if (!empty)
            throw new InvalidDataException("Spawnable CPU Ribbon cannot export because the root graph or another Spawnable produces renderers or render data outside the Ribbon's Spawnable; move them into that Spawnable or remove them.");
    }

    internal static Guid ValidateGraphProfile(GraphSnapshot graph, Guid systemId, Guid rendererId)
    {
        ArgumentNullException.ThrowIfNull(graph);
        GraphValidator.ValidateDocument(graph);
        graph = ParticleEmission.StaticCpuExport(graph);
        ParticleTopology.RejectUnsupported(graph);
        if (ResourceIdentityExport.HasEmbeddedMetadata(graph))
            throw new InvalidDataException("Private CPU Ribbon does not support embedded resource mappings.");
        if (graph.ExposedItems is { Count: > 0 } ||
            graph.Nodes.Any(node => node.GroupAsset is not null || node.Kind == GraphNodeKind.SpawnableGroup ||
                GameIoSchema.IsNode(node.Kind) || node.KindDomain == "GpuParticle"))
            throw new InvalidDataException("Private CPU Ribbon requires one root system and one material source without external inputs.");
        var systems = graph.Nodes.Where(node => CpuParticleSchema.IsContainer(node.Kind)).ToArray();
        if (systems.Length != 1 || systems[0].Id != systemId || systemId == Guid.Empty ||
            systems[0].ChildGraph is not { } child)
            throw new InvalidDataException("Private CPU Ribbon requires one root CPU system.");
        var renderers = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
        if (renderers.Length != 1 || renderers[0].Id != rendererId || rendererId == Guid.Empty ||
            CpuParticleSchema.Name(renderers[0].Kind) != "CpuParticleSpriteDraw")
            throw new InvalidDataException("Private CPU Ribbon requires exactly one explicit Sprite renderer.");
        if (child.Nodes.Count != 4 || child.Connections.Count != 1 ||
            child.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial") != 1 ||
            child.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn") != 1 ||
            child.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate") != 1 ||
            child.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind)).Any(stage =>
                stage.ChildGraph is null || stage.ChildGraph.Nodes.Any(node =>
                    CpuParticleSchema.IsBoundary(node.Kind) || GameIoSchema.IsNode(node.Kind) ||
                    node.ChildGraph is not null || node.GroupAsset is not null ||
                    !GraphNodeDefinition.Core.Any(definition => definition.Kind == node.Kind))))
            throw new InvalidDataException("Private CPU Ribbon does not support stage I/O, particle events, nested scopes, or project-defined stage nodes.");
        var materialEdge = child.Connections.Where(edge => edge.TargetNodeId == rendererId &&
            edge.TargetPortId == "material").ToArray();
        if (materialEdge.Length != 1 || materialEdge[0].SourcePortId != "value" ||
            child.Nodes.SingleOrDefault(node => node.Id == materialEdge[0].SourceNodeId) is not { } input ||
            CpuParticleSchema.Name(input.Kind) != "CpuParticleInputMaterial")
            throw new InvalidDataException("Private CPU Ribbon requires an explicit material input.");
        var outer = graph.Connections.Where(edge => edge.TargetNodeId == systemId &&
            edge.TargetPortId == CpuParticleSchema.PortId(input.Id)).ToArray();
        if (outer.Length != 1 || outer[0].SourcePortId != "value" ||
            graph.Nodes.SingleOrDefault(node => node.Id == outer[0].SourceNodeId) is not { } material ||
            !IsSupportedRibbonMaterial(material))
            throw new InvalidDataException("Private CPU Ribbon requires an explicit Engine Material or Procedural Material.");
        return material.Id;
    }

    internal static void SaveDelivery(string path, GraphSnapshot graph, ResourceIdentityResolver resolver,
        Guid systemId, Guid rendererId, uint relation, double widthScale)
    {
        var (package, manifest) = CompileDelivery(graph, resolver, systemId, rendererId, relation, widthScale);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }

    internal static void SaveDirectMaterialDelivery(string path, GraphSnapshot graph, ResourceIdentityResolver resolver,
        Guid systemId, Guid rendererId, uint relation, double widthScale)
    {
        var (package, manifest) = CompileDirectMaterialDelivery(graph, resolver, systemId, rendererId, relation, widthScale);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }

    internal static void SaveColorDiagnosticDelivery(string path, GraphSnapshot graph, ResourceIdentityResolver resolver,
        Guid systemId, Guid rendererId)
    {
        var (package, manifest) = CompileColorDiagnosticDelivery(graph, resolver, systemId, rendererId);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }

    internal static void SaveEngineColorDiagnosticDelivery(string path, GraphSnapshot graph, ResourceIdentityResolver resolver,
        Guid systemId, Guid rendererId)
    {
        var (package, manifest) = CompileEngineColorDiagnosticDelivery(graph, resolver, systemId, rendererId);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }

    internal static void SaveAuthoredMaterialDelivery(string path, GraphSnapshot graph, ResourceIdentityResolver resolver,
        Guid systemId, Guid rendererId)
    {
        var (package, manifest) = CompileAuthoredMaterialDelivery(graph, resolver, systemId, rendererId);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }

    private static void ValidateScene(byte[] scene, Guid systemId, string materialBinding)
    {
        using var document = JsonDocument.Parse(scene);
        var root = document.RootElement;
        if (root.ValueKind != JsonValueKind.Object ||
            root.EnumerateObject().Any(property => property.Name is not
                ("type" or "programSequence" or "nodes" or "cpuParticles" or "cpuParticleVersion")) ||
            root.GetProperty("type").GetString() != "render_config" ||
            root.GetProperty("programSequence").GetInt64() != 0 ||
            root.GetProperty("nodes").GetArrayLength() != 0 ||
            root.GetProperty("cpuParticleVersion").GetInt32() != 5 ||
            root.GetProperty("cpuParticles").GetArrayLength() != 1)
            throw new InvalidDataException("Private CPU Ribbon cannot discard other render features.");
        var draw = root.GetProperty("cpuParticles")[0];
        if (draw.ValueKind != JsonValueKind.Object ||
            draw.EnumerateObject().Any(property => property.Name is not
                ("nodeId" or "assetPath" or "blendMode" or "drawScale" or "renderGraph" or
                 "drawMatrixRowNodeIds" or "spriteAnimation" or "materials")) ||
            draw.GetProperty("nodeId").GetGuid() != systemId ||
            draw.GetProperty("assetPath").GetString() != "builtin:white" ||
            draw.GetProperty("blendMode").GetString() != "Alpha" ||
            draw.GetProperty("drawScale").GetDouble() != 1 || draw.GetProperty("renderGraph").ValueKind != JsonValueKind.String ||
            !IsAbsentOrNull(draw, "drawMatrixRowNodeIds") || !IsAbsentOrNull(draw, "spriteAnimation") ||
            !draw.TryGetProperty("materials", out var materials) || materials.GetArrayLength() != 1 ||
            materials[0].EnumerateObject().Any(property => property.Name is not ("slot" or "path")) ||
            materials[0].GetProperty("slot").GetInt32() != 0 ||
            materials[0].GetProperty("path").GetString() != materialBinding)
            throw new InvalidDataException("Private CPU Ribbon renderer or material is unsupported.");
    }

    private static bool IsAbsentOrNull(JsonElement value, string name) =>
        !value.TryGetProperty(name, out var item) || item.ValueKind == JsonValueKind.Null;

    private static byte[] Serialize(SpawnableGroupPackage package, Descriptor descriptor)
    {
        Validate(package, descriptor);
        var baseBytes = SpawnableGroupPackageBinary.Serialize(package);
        using var section = new MemoryStream();
        using (var writer = new BinaryWriter(section, Utf8, leaveOpen: true))
        {
            writer.Write("LFRD"u8);
            writer.Write((ushort)(descriptor.MaterialContract switch
            {
                null => 1,
                DirectMaterialContract or ProceduralMaterialContract when descriptor.TemplateContainerId != Guid.Empty => 17,
                DirectMaterialContract or ProceduralMaterialContract when descriptor.SpriteScene is not null => 16,
                DirectMaterialContract or ProceduralMaterialContract => descriptor.TrailSettings is not null ? 10 : descriptor.WidthWave is not null ? 8 : descriptor.WidthCurve is not null ? 6 : descriptor.Cross ? 4 : 2,
                ColorDiagnosticContract => descriptor.TrailSettings is not null ? 11 : descriptor.WidthWave is not null ? 9 : descriptor.WidthCurve is not null ? 7 : descriptor.Cross ? 5 : 3,
                UnityColorDiagnosticContract or GodotColorDiagnosticContract => descriptor.TrailSettings is null ? 14 : 15,
                _ => throw new InvalidDataException("Unknown private CPU Ribbon contract.")
            }));
            writer.Write((ushort)0);
            writer.Write(descriptor.TrailSettings is null ? 1u : 2u);
            var extended = descriptor.TrailSettings is not null || descriptor.TemplateContainerId != Guid.Empty ||
                descriptor.SpriteScene is not null ||
                (descriptor.MaterialContract is UnityColorDiagnosticContract or GodotColorDiagnosticContract);
            var childSprite = descriptor.TemplateContainerId != Guid.Empty && descriptor.SpriteScene is not null;
            writer.Write((descriptor.Cross ? 1u : 0u) | (extended && descriptor.WidthCurve is not null ? 2u : 0u) |
                (extended && descriptor.WidthWave is not null ? 4u : 0u) | (childSprite ? 8u : 0u));
            foreach (var id in new[] { descriptor.SystemId, descriptor.RendererId, descriptor.MaterialResourceId, descriptor.ProjectId })
                writer.Write(id.ToByteArray(bigEndian: true));
            writer.Write(descriptor.Relation);
            writer.Write(descriptor.WidthScale);
            WriteText(writer, descriptor.Engine, 32);
            WriteText(writer, descriptor.BindingFormat, 128);
            WriteText(writer, descriptor.MaterialBinding, 512);
            if (descriptor.MaterialContract is not null)
                WriteText(writer, descriptor.MaterialContract, 128);
            if (descriptor.WidthCurve is { } curve)
            {
                writer.Write((uint)curve.Keys.Count);
                foreach (var key in curve.Keys)
                {
                    writer.Write(key.TimeSeconds);
                    writer.Write(key.Value);
                    writer.Write(key.InSlope);
                    writer.Write(key.OutSlope);
                    writer.Write(key.InWeight);
                    writer.Write(key.OutWeight);
                    writer.Write((uint)key.Interpolation);
                }
                if (descriptor.WidthWave is { } wave)
                {
                    writer.Write(wave.Amplitude);
                    writer.Write(wave.DistanceCycles);
                    writer.Write(wave.CyclesPerSecond);
                    writer.Write(wave.PhaseCycles);
                }
            }
            if (descriptor.TrailSettings is { } trail)
            {
                writer.Write((uint)trail.MaxParticles);
                writer.Write((uint)trail.MaxPoints);
                writer.Write(trail.MinDistance);
            }
            if (descriptor.SpriteScene is { } spriteScene)
            {
                writer.Write(descriptor.SpriteRendererId.ToByteArray(bigEndian: true));
                writer.Write(spriteScene.Length);
                writer.Write(spriteScene);
            }
            if (descriptor.TemplateContainerId != Guid.Empty)
                writer.Write(descriptor.TemplateContainerId.ToByteArray(bigEndian: true));
        }
        var sectionBytes = section.ToArray();
        if (baseBytes.Length > MaxBlob || sectionBytes.Length > MaxBlob ||
            (long)baseBytes.Length + sectionBytes.Length + 32 > MaxPackage)
            throw new InvalidDataException("Private CPU Ribbon package is too large.");
        using var output = new MemoryStream();
        using var binary = new BinaryWriter(output, Utf8, leaveOpen: true);
        binary.Write("LFXP"u8);
        binary.Write((ushort)7);
        binary.Write((ushort)24);
        binary.Write((long)(32 + baseBytes.Length + sectionBytes.Length));
        binary.Write(SpawnableGroupPackage.FormatVersion);
        binary.Write(0u);
        binary.Write(baseBytes.Length);
        binary.Write(baseBytes);
        binary.Write(sectionBytes.Length);
        binary.Write(sectionBytes);
        return output.ToArray();
    }

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) Deserialize(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.Legacy);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeDirectMaterial(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.DirectMaterial);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeColorDiagnostic(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.ColorDiagnostic);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeCrossMaterial(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.CrossMaterial);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeCrossDiagnostic(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.CrossDiagnostic);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeWidthMaterial(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.WidthMaterial);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeWidthDiagnostic(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.WidthDiagnostic);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeWaveMaterial(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.WaveMaterial);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeWaveDiagnostic(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.WaveDiagnostic);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeTrailMaterial(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.TrailMaterial);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeTrailDiagnostic(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.TrailDiagnostic);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeSharedSpriteMaterial(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.SharedSpriteMaterial);

    internal static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeChildMaterial(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat) =>
        DeserializeCore(bytes, target, bindingFormat, Profile.ChildMaterial);

    private static (SpawnableGroupPackage Package, Descriptor Descriptor) DeserializeCore(
        ReadOnlySpan<byte> bytes, EngineProjectIdentity target, string bindingFormat, Profile profile)
    {
        if (bytes.Length < 32 || bytes.Length > MaxPackage || !bytes[..4].SequenceEqual("LFXP"u8) ||
            BinaryPrimitives.ReadUInt16LittleEndian(bytes[4..]) != 7 ||
            BinaryPrimitives.ReadUInt16LittleEndian(bytes[6..]) != 24 ||
            BinaryPrimitives.ReadInt64LittleEndian(bytes[8..]) != bytes.Length ||
            BinaryPrimitives.ReadInt32LittleEndian(bytes[16..]) != SpawnableGroupPackage.FormatVersion ||
            BinaryPrimitives.ReadUInt32LittleEndian(bytes[20..]) != 0)
            throw new InvalidDataException("Unsupported or malformed private CPU Ribbon package.");
        try
        {
            using var stream = new MemoryStream(bytes[24..].ToArray(), writable: false);
            using var reader = new BinaryReader(stream, Utf8);
            var baseBytes = ReadBlob(reader);
            var trail = profile is Profile.TrailMaterial or Profile.TrailDiagnostic;
            var widthProfile = profile is Profile.WidthMaterial or Profile.WidthDiagnostic or Profile.WaveMaterial or Profile.WaveDiagnostic;
            var widthWave = profile is Profile.WaveMaterial or Profile.WaveDiagnostic;
            var sharedSprite = profile == Profile.SharedSpriteMaterial;
            var childScope = profile == Profile.ChildMaterial;
            var section = ReadBlob(reader, sharedSprite || childScope ? 8192 : widthProfile || trail ? 4096 : 1024);
            if (stream.Position != stream.Length) throw new InvalidDataException("Unexpected package data.");
            var package = SpawnableGroupPackageBinary.Deserialize(baseBytes);
            if (!SpawnableGroupPackageBinary.Serialize(package).AsSpan().SequenceEqual(baseBytes))
                throw new InvalidDataException("Noncanonical private CPU Ribbon base package.");
            using var sectionStream = new MemoryStream(section, writable: false);
            using var fields = new BinaryReader(sectionStream, Utf8);
            if (!fields.ReadBytes(4).AsSpan().SequenceEqual("LFRD"u8) ||
                fields.ReadUInt16() != (ushort)(profile switch
                {
                    Profile.Legacy => 1,
                    Profile.DirectMaterial => 2,
                    Profile.ColorDiagnostic => 3,
                    Profile.CrossMaterial => 4,
                    Profile.CrossDiagnostic => 5,
                    Profile.WidthMaterial => 6,
                    Profile.WidthDiagnostic => 7,
                    Profile.WaveMaterial => 8,
                    Profile.WaveDiagnostic => 9,
                    Profile.TrailMaterial => 10,
                    Profile.TrailDiagnostic => 11,
                    Profile.SharedSpriteMaterial => 16,
                    Profile.ChildMaterial => 17,
                    _ => 0
                }) ||
                fields.ReadUInt16() != 0)
                throw new InvalidDataException("Unsupported private CPU Ribbon policy.");
            // LFRD 17 selects Trail by policy 2 (like schemas 10/11) instead of
            // by schema number.
            var policy = fields.ReadUInt32();
            if ((childScope || sharedSprite) && policy == 2u) trail = true;
            if (policy != (trail ? 2u : 1u))
                throw new InvalidDataException("Unsupported private CPU Ribbon policy.");
            var flags = fields.ReadUInt32();
            // LFRD 16 bits 0..2 and LFRD 17 bits 0..3 (bit 3 shared Sprite)
            // combine freely with Chain/Trail; wave still requires a profile.
            if (childScope ? (flags & ~15u) != 0 || (flags & 4u) != 0 && (flags & 2u) == 0 :
                trail || sharedSprite ? (flags & ~7u) != 0 || (flags & 4u) != 0 && (flags & 2u) == 0 :
                widthProfile ? flags > 1 : flags != (profile is Profile.CrossMaterial or Profile.CrossDiagnostic ? 1u : 0u))
                throw new InvalidDataException("Unsupported private CPU Ribbon flags.");
            if (childScope) { widthProfile = (flags & 2u) != 0; widthWave = (flags & 4u) != 0; sharedSprite = (flags & 8u) != 0; }
            if (trail || sharedSprite) { widthProfile = (flags & 2u) != 0; widthWave = (flags & 4u) != 0; }
            Guid Id() { var b = fields.ReadBytes(16); if (b.Length != 16) throw new EndOfStreamException(); return new Guid(b, bigEndian: true); }
            var descriptor = new Descriptor(Id(), Id(), Id(), Id(), fields.ReadUInt32(), fields.ReadDouble(),
                ReadText(fields, 32), ReadText(fields, 128), ReadText(fields, 512),
                profile != Profile.Legacy ? ReadText(fields, 128) : null,
                (flags & 1u) != 0);
            if (widthProfile)
            {
                var count = fields.ReadUInt32();
                if (count is < 1 or > CpuRibbonWidthProfile.MaximumKeys)
                    throw new InvalidDataException("Invalid private CPU Ribbon width key count.");
                var keys = new List<FCurveKey>((int)count);
                for (var index = 0u; index < count; index++)
                {
                    var distance = fields.ReadDouble();
                    var value = fields.ReadDouble();
                    var inSlope = fields.ReadDouble();
                    var outSlope = fields.ReadDouble();
                    var inWeight = fields.ReadDouble();
                    var outWeight = fields.ReadDouble();
                    var interpolation = fields.ReadUInt32();
                    if (interpolation > 2) throw new InvalidDataException("Invalid CPU Ribbon width interpolation.");
                    keys.Add(new(Guid.NewGuid(), distance, value, inSlope, outSlope,
                        (CurveInterpolation)interpolation, inWeight, outWeight));
                }
                descriptor = descriptor with { WidthCurve = new(keys) };
            }
            if (widthWave)
                descriptor = descriptor with { WidthWave = new(fields.ReadDouble(), fields.ReadDouble(), fields.ReadDouble(), fields.ReadDouble()) };
            if (trail)
            {
                var maxParticles = fields.ReadUInt32();
                var maxPoints = fields.ReadUInt32();
                var minDistance = fields.ReadDouble();
                if (maxParticles > 64 || maxPoints > 8)
                    throw new InvalidDataException("Invalid private CPU Ribbon Trail limits.");
                descriptor = descriptor with { TrailSettings = new((int)maxParticles, (int)maxPoints, minDistance) };
            }
            if (sharedSprite)
            {
                var spriteRendererId = Id();
                var sceneLength = fields.ReadInt32();
                if (sceneLength is < 1 or > SharedSpriteSceneMaxBytes ||
                    sceneLength > sectionStream.Length - sectionStream.Position)
                    throw new InvalidDataException("Invalid Ribbon + Sprite scene length.");
                descriptor = descriptor with { SpriteRendererId = spriteRendererId, SpriteScene = fields.ReadBytes(sceneLength) };
            }
            if (childScope)
            {
                var templateId = Id();
                if (templateId == Guid.Empty)
                    throw new InvalidDataException("Invalid Spawnable CPU Ribbon template.");
                descriptor = descriptor with { TemplateContainerId = templateId };
            }
            if (sectionStream.Position != sectionStream.Length || target.ProjectId != descriptor.ProjectId ||
                target.Engine != descriptor.Engine ||
                (bindingFormat != descriptor.BindingFormat &&
                 !(descriptor.MaterialContract == ProceduralMaterialContract && descriptor.BindingFormat == "libera.procedural-material")) ||
                (profile is Profile.DirectMaterial or Profile.CrossMaterial or Profile.WidthMaterial or Profile.WaveMaterial or Profile.TrailMaterial or Profile.SharedSpriteMaterial or Profile.ChildMaterial) && descriptor.MaterialContract is not (DirectMaterialContract or ProceduralMaterialContract) ||
                (profile is Profile.ColorDiagnostic or Profile.CrossDiagnostic or Profile.WidthDiagnostic or Profile.WaveDiagnostic or Profile.TrailDiagnostic) && descriptor.MaterialContract != ColorDiagnosticContract)
                throw new InvalidDataException("Private CPU Ribbon target or section mismatch.");
            Validate(package, descriptor);
            return (package, descriptor);
        }
        catch (Exception ex) when (ex is EndOfStreamException or DecoderFallbackException)
        {
            throw new InvalidDataException("Truncated or invalid private CPU Ribbon package.", ex);
        }
    }

    private static bool IsValidRibbonScene(byte[] scene, string? materialContract)
    {
        if (materialContract != ProceduralMaterialContract)
            return scene.AsSpan().SequenceEqual(EmptyScene);
        if (scene.AsSpan().SequenceEqual(EmptyScene))
            return true;
        using var doc = JsonDocument.Parse(scene);
        var root = doc.RootElement;
        return root.ValueKind == JsonValueKind.Object &&
            root.TryGetProperty("type", out var type) && type.ValueKind == JsonValueKind.String &&
            type.GetString() == "render_config" &&
            root.TryGetProperty("nodes", out var nodes) && nodes.ValueKind == JsonValueKind.Array &&
            nodes.GetArrayLength() == 0 &&
            !root.TryGetProperty("cpuParticles", out _);
    }

    private static void Validate(SpawnableGroupPackage package, Descriptor d)
    {
        var validContract = d.MaterialContract switch
        {
            null => true,
            DirectMaterialContract or ColorDiagnosticContract => d.Engine == "Unreal" && d.BindingFormat == "unreal.object-path",
            ProceduralMaterialContract => d.Engine == "Unreal" && d.BindingFormat == "libera.procedural-material",
            UnityColorDiagnosticContract => d.Engine == "Unity" && d.BindingFormat == "unity.asset-guid-local-id.v1",
            GodotColorDiagnosticContract => d.Engine == "Godot" && d.BindingFormat == "godot.res-path.v1",
            _ => false
        };
        if (d.Cross && d.MaterialContract is null || d.WidthWave is not null && d.WidthCurve is null ||
            !validContract ||
            d.MaterialContract == ColorDiagnosticContract && (d.Relation != 1 || d.TrailSettings is null && d.WidthCurve is null && d.WidthScale != 1) ||
            (d.MaterialContract is UnityColorDiagnosticContract or GodotColorDiagnosticContract) && d.Relation != 1 ||
            d.TrailSettings is not null && (d.Relation != 1 || d.MaterialContract is null) ||
            d.SystemId == Guid.Empty || d.RendererId == Guid.Empty || d.MaterialResourceId == Guid.Empty ||
            d.ProjectId == Guid.Empty || d.Relation == 0 || !double.IsFinite(d.WidthScale) ||
            d.WidthScale < 0 || d.WidthScale > 10000 ||
            package.RootGpuContainers.Count != 0 || package.GameIoPorts.Count != 0 ||
            // Spawnable lifecycle (routes, child Delay, root On Destroy) is
            // only meaningful, and only accepted, with child scopes (LFRD 17).
            d.TemplateContainerId == Guid.Empty && (package.DestroyRoutes.Count != 0 ||
                package.SignalRoutes.Count != 0 || package.HasChildDeferredSignals ||
                package.OnDestroyNodeId is not null) ||
            !IsValidRibbonScene(package.RootRenderConfiguration, d.MaterialContract) ||
            package.RootGpuPrograms.Length != 0 && !package.RootGpuPrograms.AsSpan().SequenceEqual(EmptyGpu) ||
            (d.TemplateContainerId == Guid.Empty
                ? package.Templates.Count != 0 || package.HasDeferredSignals || package.OnStartNodeId is not null ||
                  (d.MaterialContract != ProceduralMaterialContract && !IsEmptyParent(package.ParentBytecode)) ||
                  !HasCpuProfile(package.CpuPrograms, d.SystemId)
                : !IsChildPackage(package, d)))
            throw new InvalidDataException("Invalid private root CPU Ribbon package.");
        if (d.SpriteScene is not null || d.SpriteRendererId != Guid.Empty)
        {
            if (d.SpriteScene is null || d.MaterialContract != DirectMaterialContract ||
                d.Relation != 1 || d.SpriteRendererId == Guid.Empty || d.SpriteRendererId == d.RendererId ||
                d.SpriteRendererId == d.SystemId || d.SpriteRendererId == d.MaterialResourceId)
                throw new InvalidDataException("Invalid Ribbon + Sprite descriptor.");
            ValidateSharedSpriteScene(d.SpriteScene, d.SystemId, d.SpriteRendererId);
        }
        if (d.WidthCurve is not null)
            CpuRibbonWidthProfile.Validate(new(d.WidthScale, d.WidthCurve));
        if (d.WidthWave is not null) CpuRibbonWidthProfile.ValidateWave(d.WidthWave);
        if (d.TrailSettings is not null) CpuRibbonTrailSettings.Validate(d.TrailSettings);
        ValidateText(d.Engine, 32);
        ValidateText(d.BindingFormat, 128);
        ValidateText(d.MaterialBinding, 512);
        if (d.MaterialContract is not null) ValidateText(d.MaterialContract, 128);
    }

    // LFRD 17: exactly the one root-level template carries the CPU system.
    private static bool IsChildPackage(SpawnableGroupPackage package, Descriptor d) =>
        d.MaterialContract == DirectMaterialContract && d.Relation == 1 &&
        d.TemplateContainerId != d.SystemId && d.TemplateContainerId != d.RendererId &&
        package.CpuPrograms.Length == 0 &&
        package.Templates.Count(item => item.ContainerId == d.TemplateContainerId) == 1 &&
        package.Templates.All(item => item.GpuContainers.Count == 0 &&
            IsValidRibbonScene(item.RenderConfiguration, d.MaterialContract) &&
            (item.GpuPrograms.Length == 0 || item.GpuPrograms.AsSpan().SequenceEqual(EmptyGpu)) &&
            (item.ContainerId == d.TemplateContainerId
                ? HasCpuProfile(item.CpuPrograms, d.SystemId)
                : item.CpuPrograms.Length == 0));

    private static void ValidateText(string text, int limit)
    {
        if (string.IsNullOrEmpty(text) || text.Contains('\0') || Utf8.GetByteCount(text) > limit)
            throw new InvalidDataException("Invalid private CPU Ribbon binding.");
    }

    internal static bool IsEmptyParent(byte[] bytecode) =>
        bytecode.Length >= 16 && bytecode.AsSpan(0, 4).SequenceEqual("LFXB"u8) &&
        BinaryPrimitives.ReadInt32LittleEndian(bytecode.AsSpan(8, 4)) == 0;

    internal static bool HasCpuProfile(byte[] payload, Guid systemId)
    {
        try
        {
            using var stream = new MemoryStream(payload, writable: false);
            using var reader = new BinaryReader(stream, Utf8);
            var version = reader.ReadUInt32();
            if (version is not (2 or 3) || reader.ReadUInt32() != 1 ||
                new Guid(ReadExact(reader, 16), bigEndian: true) != systemId)
                return false;
            _ = reader.ReadUInt32(); // capacity
            _ = reader.ReadUInt32(); // seed
            _ = reader.ReadUInt32(); // queue capacity
            _ = reader.ReadDouble(); // rate
            _ = reader.ReadUInt32(); // burst
            _ = reader.ReadDouble(); // warmup
            if (ReadExact(reader, 16).Any(value => value != 0)) return false;
            _ = reader.ReadUInt32(); // emission component
            _ = reader.ReadUInt32(); // custom count
            if (version == 3)
            {
                if (ReadExact(reader, 16).Any(value => value != 0)) return false;
                _ = reader.ReadUInt32(); // rate component
            }
            for (var index = 0; index < 2; index++)
            {
                _ = ReadExact(reader, 16); // stage entry
                _ = ReadBlob(reader);
                if (reader.ReadUInt32() != 0) return false;
            }
            if (ReadBlob(reader, 4096).Length != 0) return false;
            return stream.Position == stream.Length;
        }
        catch (EndOfStreamException) { return false; }
        catch (InvalidDataException) { return false; }
    }

    private static byte[] ReadExact(BinaryReader reader, int count)
    {
        var bytes = reader.ReadBytes(count);
        if (bytes.Length != count) throw new EndOfStreamException();
        return bytes;
    }
    private static void WriteText(BinaryWriter writer, string text, int limit)
    {
        ValidateText(text, limit);
        var bytes = Utf8.GetBytes(text);
        writer.Write(bytes.Length);
        writer.Write(bytes);
    }
    private static byte[] ReadBlob(BinaryReader reader, int maximum = MaxBlob)
    {
        var length = reader.ReadInt32();
        if (length < 0 || length > maximum || length > reader.BaseStream.Length - reader.BaseStream.Position)
            throw new InvalidDataException("Invalid private CPU Ribbon blob.");
        return reader.ReadBytes(length);
    }
    private static string ReadText(BinaryReader reader, int limit)
    {
        var length = reader.ReadInt32();
        if (length <= 0 || length > limit || length > reader.BaseStream.Length - reader.BaseStream.Position)
            throw new InvalidDataException("Invalid private CPU Ribbon binding.");
        var text = Utf8.GetString(reader.ReadBytes(length));
        ValidateText(text, limit);
        return text;
    }
}
