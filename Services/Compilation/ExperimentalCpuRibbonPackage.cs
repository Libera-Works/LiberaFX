using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Compilation;

// Private fixture/adapter path. This is not the Trail/Chain authoring contract.
internal static class ExperimentalCpuRibbonPackage
{
    internal sealed record Descriptor(Guid SystemId, Guid RendererId, Guid MaterialResourceId,
        Guid ProjectId, uint Relation, double WidthScale, string Engine, string BindingFormat, string MaterialBinding,
        string? MaterialContract = null, bool Cross = false, FCurveSnapshot? WidthCurve = null,
        CpuRibbonWidthWave? WidthWave = null, CpuRibbonTrailSettings? TrailSettings = null);

    internal const string LegacyMaterialContract = "cpu-ribbon-translucent-vertex-rgba-uv-v1";
    internal const string DirectMaterialContract = "unreal.cpu-unlit-translucent-rgba-uv0-v1";
    internal const string ColorDiagnosticContract = "unreal.cpu-pie-vertex-color-diagnostic-v1";
    internal const string UnityColorDiagnosticContract = "unity.cpu-vertex-color-diagnostic-v1";
    internal const string GodotColorDiagnosticContract = "godot.cpu-vertex-color-diagnostic-v1";

    private enum Profile { Legacy, DirectMaterial, ColorDiagnostic, CrossMaterial, CrossDiagnostic, WidthMaterial, WidthDiagnostic, WaveMaterial, WaveDiagnostic, TrailMaterial, TrailDiagnostic, EngineColorDiagnostic }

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

    internal static (byte[] Package, byte[] Manifest) CompileCrossMaterialDelivery(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, Guid rendererId)
    {
        var (sanitized, settings) = RemoveAuthoredDiagnostic(graph, systemId);
        if (settings.Ribbon != ParticleRibbonMode.Cross && settings.Version is not (ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion))
            throw new InvalidDataException("Enable the Cross or width-profile Ribbon source before creating this material package.");
        return CompileDeliveryCore(sanitized, resolver, systemId, rendererId, 1, settings.Width,
            settings.Version == ParticleTopology.TrailVersion ? Profile.TrailMaterial :
            settings.Version == ParticleTopology.WidthWaveVersion ? Profile.WaveMaterial :
            settings.Version == ParticleTopology.WidthProfileVersion ? Profile.WidthMaterial : Profile.CrossMaterial,
            settings.Ribbon == ParticleRibbonMode.Cross, settings.WidthCurve, settings.WidthWave, settings.TrailSettings);
    }

    internal static (byte[] Package, byte[] Manifest) CompileEngineColorDiagnosticDelivery(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, Guid rendererId)
    {
        var (sanitized, settings) = RemoveAuthoredDiagnostic(graph, systemId);
        return CompileDeliveryCore(sanitized, resolver, systemId, rendererId, 1, settings.Width,
            Profile.EngineColorDiagnostic, settings.Ribbon == ParticleRibbonMode.Cross,
            settings.WidthCurve, settings.WidthWave, settings.TrailSettings);
    }

    internal static Guid ValidateCrossMaterialGraph(GraphSnapshot graph, Guid systemId, Guid rendererId)
    {
        var (sanitized, settings) = RemoveAuthoredDiagnostic(graph, systemId);
        if (settings.Ribbon != ParticleRibbonMode.Cross && settings.Version is not (ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion))
            throw new InvalidDataException("Enable the Cross or width-profile Ribbon source first.");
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
        CpuRibbonTrailSettings? trailSettings = null)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ArgumentNullException.ThrowIfNull(resolver);
        var materialId = ValidateGraphProfile(graph, systemId, rendererId);
        var engineDiagnostic = profile == Profile.EngineColorDiagnostic;
        if ((engineDiagnostic ? resolver.Project.Engine is not ("Unity" or "Godot") : resolver.Project.Engine != "Unreal") ||
            resolver.Project.ProjectId == Guid.Empty ||
            relation == 0 || !double.IsFinite(widthScale) || widthScale < 0 || widthScale > 10000)
            throw new InvalidDataException("Unsupported private CPU Ribbon settings or target.");
        if (graph.ResourceIdentities is { } identities && !ResourceIdentityStore.ContentEquals(identities, resolver.Document))
            throw new InvalidDataException("Private CPU Ribbon resource snapshot differs from the graph.");
        var delivery = PrivateRibbonResourceDelivery.ResolveRootMaterial(resolver, materialId);
        var expectedFormat = resolver.Project.Engine switch
        {
            "Unity" when engineDiagnostic => "unity.asset-guid-local-id.v1",
            "Godot" when engineDiagnostic => "godot.res-path.v1",
            _ => "unreal.object-path"
        };
        if (delivery.Binding is not { } binding || binding.Format != expectedFormat)
            throw new InvalidDataException("Private CPU Ribbon material binding is unavailable or unsupported.");
        var context = new ResourceIdentityRenderContext(resolver, requireMappings: true, graph: graph);
        var package = SpawnableGroupPackage.Compile(graph, resourceContext: context);
        if (package.Templates.Count != 0 || package.RootGpuContainers.Count != 0 ||
            package.DestroyRoutes.Count != 0 || package.SignalRoutes.Count != 0 || package.GameIoPorts.Count != 0 ||
            package.HasDeferredSignals || package.HasChildDeferredSignals || package.OnStartNodeId is not null ||
            package.OnDestroyNodeId is not null || !IsEmptyParent(package.ParentBytecode) ||
            package.RootGpuPrograms.Length != 0 && !package.RootGpuPrograms.AsSpan().SequenceEqual(EmptyGpu))
            throw new InvalidDataException("Private CPU Ribbon does not support child or GPU scopes.");
        ValidateScene(package.RootRenderConfiguration, systemId,
            context.ResolvePath(materialId, "material:0", "material", ""));
        var descriptor = new Descriptor(systemId, rendererId, delivery.Use.ResourceId, resolver.Project.ProjectId,
            relation, widthScale, resolver.Project.Engine, binding.Format, binding.Value,
            profile switch
            {
                Profile.Legacy => null,
                Profile.DirectMaterial or Profile.CrossMaterial or Profile.WidthMaterial or Profile.WaveMaterial or Profile.TrailMaterial => DirectMaterialContract,
                Profile.ColorDiagnostic or Profile.CrossDiagnostic or Profile.WidthDiagnostic or Profile.WaveDiagnostic or Profile.TrailDiagnostic => ColorDiagnosticContract,
                Profile.EngineColorDiagnostic when resolver.Project.Engine == "Unity" => UnityColorDiagnosticContract,
                Profile.EngineColorDiagnostic when resolver.Project.Engine == "Godot" => GodotColorDiagnosticContract,
                _ => throw new InvalidDataException("Unknown private CPU Ribbon profile.")
            }, cross || profile is Profile.CrossMaterial or Profile.CrossDiagnostic, widthCurve, widthWave, trailSettings);
        var binary = Serialize(package with { RootRenderConfiguration = EmptyScene }, descriptor);
        var manifest = PrivateRibbonResourceDelivery.CreateManifest(binary, resolver.Project,
            systemId, rendererId, delivery, descriptor.MaterialContract ?? LegacyMaterialContract);
        return (binary, manifest);
    }

    internal static Guid ValidateGraphProfile(GraphSnapshot graph, Guid systemId, Guid rendererId)
    {
        ArgumentNullException.ThrowIfNull(graph);
        GraphValidator.ValidateDocument(graph);
        ParticleTopology.RejectUnsupported(graph);
        if (ResourceIdentityExport.HasEmbeddedMetadata(graph))
            throw new InvalidDataException("Private CPU Ribbon does not support embedded resource mappings.");
        if (graph.Nodes.Count != 2 || graph.Connections.Count != 1 || graph.ExposedItems is { Count: > 0 } ||
            graph.Nodes.Any(node => node.GroupAsset is not null))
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
            GraphNodeDefinition.Find(material.Kind)?.TypeName != "EngineMaterial")
            throw new InvalidDataException("Private CPU Ribbon requires an explicit Engine Material.");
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

    internal static void SaveCrossMaterialDelivery(string path, GraphSnapshot graph, ResourceIdentityResolver resolver,
        Guid systemId, Guid rendererId)
    {
        var (package, manifest) = CompileCrossMaterialDelivery(graph, resolver, systemId, rendererId);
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
                ("nodeId" or "assetPath" or "blendMode" or "drawScale" or "billboard" or
                 "drawMatrixRowNodeIds" or "spriteAnimation" or "materials")) ||
            draw.GetProperty("nodeId").GetGuid() != systemId ||
            draw.GetProperty("assetPath").GetString() != "builtin:white" ||
            draw.GetProperty("blendMode").GetString() != "Alpha" ||
            draw.GetProperty("drawScale").GetDouble() != 1 || !draw.GetProperty("billboard").GetBoolean() ||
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
                DirectMaterialContract => descriptor.TrailSettings is not null ? 10 : descriptor.WidthWave is not null ? 8 : descriptor.WidthCurve is not null ? 6 : descriptor.Cross ? 4 : 2,
                ColorDiagnosticContract => descriptor.TrailSettings is not null ? 11 : descriptor.WidthWave is not null ? 9 : descriptor.WidthCurve is not null ? 7 : descriptor.Cross ? 5 : 3,
                UnityColorDiagnosticContract or GodotColorDiagnosticContract => descriptor.TrailSettings is null ? 14 : 15,
                _ => throw new InvalidDataException("Unknown private CPU Ribbon contract.")
            }));
            writer.Write((ushort)0);
            writer.Write(descriptor.TrailSettings is null ? 1u : 2u);
            var extended = descriptor.TrailSettings is not null ||
                (descriptor.MaterialContract is UnityColorDiagnosticContract or GodotColorDiagnosticContract);
            writer.Write((descriptor.Cross ? 1u : 0u) | (extended && descriptor.WidthCurve is not null ? 2u : 0u) | (extended && descriptor.WidthWave is not null ? 4u : 0u));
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
            var section = ReadBlob(reader, widthProfile || trail ? 4096 : 1024);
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
                    _ => 0
                }) ||
                fields.ReadUInt16() != 0 || fields.ReadUInt32() != (trail ? 2u : 1u))
                throw new InvalidDataException("Unsupported private CPU Ribbon policy.");
            var flags = fields.ReadUInt32();
            if (trail ? (flags & ~7u) != 0 || (flags & 4u) != 0 && (flags & 2u) == 0 :
                widthProfile ? flags > 1 : flags != (profile is Profile.CrossMaterial or Profile.CrossDiagnostic ? 1u : 0u))
                throw new InvalidDataException("Unsupported private CPU Ribbon flags.");
            if (trail) { widthProfile = (flags & 2u) != 0; widthWave = (flags & 4u) != 0; }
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
            if (sectionStream.Position != sectionStream.Length || target.ProjectId != descriptor.ProjectId ||
                target.Engine != descriptor.Engine || bindingFormat != descriptor.BindingFormat ||
                (profile is Profile.DirectMaterial or Profile.CrossMaterial or Profile.WidthMaterial or Profile.WaveMaterial or Profile.TrailMaterial) && descriptor.MaterialContract != DirectMaterialContract ||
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

    private static void Validate(SpawnableGroupPackage package, Descriptor d)
    {
        var validContract = d.MaterialContract switch
        {
            null => true,
            DirectMaterialContract or ColorDiagnosticContract => d.Engine == "Unreal" && d.BindingFormat == "unreal.object-path",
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
            d.WidthScale < 0 || d.WidthScale > 10000 || package.Templates.Count != 0 ||
            package.RootGpuContainers.Count != 0 || package.DestroyRoutes.Count != 0 ||
            package.SignalRoutes.Count != 0 || package.GameIoPorts.Count != 0 || package.HasDeferredSignals ||
            package.HasChildDeferredSignals || package.OnStartNodeId is not null || package.OnDestroyNodeId is not null ||
            !IsEmptyParent(package.ParentBytecode) ||
            !package.RootRenderConfiguration.AsSpan().SequenceEqual(EmptyScene) ||
            package.RootGpuPrograms.Length != 0 && !package.RootGpuPrograms.AsSpan().SequenceEqual(EmptyGpu) ||
            !HasCpuProfile(package.CpuPrograms, d.SystemId))
            throw new InvalidDataException("Invalid private root CPU Ribbon package.");
        if (d.WidthCurve is not null)
            CpuRibbonWidthProfile.Validate(new(d.WidthScale, d.WidthCurve));
        if (d.WidthWave is not null) CpuRibbonWidthProfile.ValidateWave(d.WidthWave);
        if (d.TrailSettings is not null) CpuRibbonTrailSettings.Validate(d.TrailSettings);
        ValidateText(d.Engine, 32);
        ValidateText(d.BindingFormat, 128);
        ValidateText(d.MaterialBinding, 512);
        if (d.MaterialContract is not null) ValidateText(d.MaterialContract, 128);
    }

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
