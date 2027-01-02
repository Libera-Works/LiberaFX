using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

public static partial class SpawnableGroupPackageBinary
{
    private const ushort FormatVersion = LiberaFx.Models.FormatVersions.SpawnablePackageBinary;
    private const ushort HeaderSize = 24;
    private const int MaximumPackageBytes = 512 * 1024 * 1024;
    private const int MaximumBlobBytes = 256 * 1024 * 1024;
    private const int MaximumMetadataItems = 100_000;
    private static readonly byte[] Magic = "LFXP"u8.ToArray();
    // #141: header flag (the u32 after the package version): the package ends with the saved asset's identity.
    private const uint HeaderAssetId = 1;
    // #147: header flag: a fixed-step block (u16 rate, u8 max steps) follows the keep-alive flags, before the identity.
    private const uint HeaderFixedStep = 2;
    // #180: one end-when-idle boolean per template after the fixed-step block (Effect nodes).
    private const uint HeaderTemplateEndWhenIdle = 4;
    // #180: one u16 per template after the end-when-idle flags: 0xFFFF = its own body, otherwise the index of an
    // earlier template whose body (bytecode, render configuration, GPU block, CPU programs) it
    // shares; a sharing template stores those four blobs empty. Effect nodes of the same file share one body.
    private const uint HeaderTemplateBodies = 8;
    private const ushort OwnBody = 0xFFFF;
    // #203: the effect's dependency table (dependency-graph.md §7) follows the template bodies, before the identity.
    private const uint HeaderDependencies = 16;
    // #416: the seeds typed in the effect after the libraries, before the asset identity: the effect's own (u32), then per
    // template its source (u8: 0 the play, 1 a number, 2 truly random) and, with 1, its seed (u32).
    private const uint HeaderSeeds = 32;
    // #416: no data: where the seed of a play comes from, and whether it takes one from the game's shared source.
    private const uint HeaderSeedShared = 32768;
    private const uint HeaderSeedTrulyRandom = 65536;
    private const uint HeaderTakesShared = 131072;
    // #416: the systems that do not follow the effect's seed, after the warm-up: u32 count, then each system's id and source (u8) in
    // ascending order of the ids; and, without data, that something in the effect is truly random: a system, a group or a Random node.
    private const uint HeaderSystemSeeds = 524288;
    private const uint HeaderTakesTrulyRandom = 1048576;
    // #391: no data: a row is off at a Feature Level (docs/design/target-renderers.md §12).
    private const uint HeaderFeatureLevels = 2097152;
    // #515: the groups whose pin Paused is wired, after the system seeds: u32 count, then in ascending order the template's index
    // (u32), the node of the owner that gives the Bool and its component (u8).
    private const uint HeaderPauses = 4194304;
    /// <summary>#654: the longest Trail of the root's CPU particles, after the effect's Life Time.</summary>
    private const uint HeaderRootTrail = 8388608;
    private static bool HasTrulyRandom(IReadOnlyList<PackageSystemSeed> systems, IReadOnlyList<SpawnableTemplate> templates) =>
        systems.Any(system => system.Source == SystemSeedSource.TrulyRandom) || templates.Any(template => template.Seed?.Source == SystemSeedSource.TrulyRandom);
    private static bool HasSeeds(SpawnableGroupPackage package) => package.Seed != 0 || package.Templates.Any(template => template.Seed is not null);
    // #251: the compiler's cost weight (u64, never 0; thread-provider.md §6b) follows the seeds, before the identity.
    private const uint HeaderCostWeight = 128;
    // #262: one u16 per template, the index in its inputs of its Instance Matrix's row 0 (NoInstanceMatrix: none).
    private const uint HeaderInstanceMatrix = 256;
    private const ushort NoInstanceMatrix = 0xFFFF;
    // #290: two pairs of f64 seconds and one byte (1 = known for every program, 0 = not): Seconds and Known, how long the
    // root's GPU particles can outlive emission, children of their events included; FinishSeconds and FinishKnown, the
    // same after Finish, when no child is born (game-api.md §6). Present when the root has GPU particles or fluids.
    private const uint HeaderRootGpuLifetime = 512;
    // #290: the global ports after the root GPU lifetime, before the identity (WriteGlobals).
    public const uint HeaderGlobalGameIo = 1024;
    // #369: per template one byte of TemplateLife bits, each followed by what it names, after the root's GPU lifetime.
    private const uint HeaderTemplateLife = 2048;
    private const byte TemplateLifeGpuLifetime = 1;
    private const byte TemplateLifeOnDestroy = 2;
    // #377: a placed effect with Fields of its own, and whether they stand at its node's Matrix; no data follows either.
    private const byte TemplateLifeOwnFields = 4;
    private const byte TemplateLifeFieldsAtMatrix = 8;
    private const byte TemplateLifeTrail = 16; // #654
    private const byte TemplateLifeBits = 31;
    // #369: the id of the effect's own Life Time node, after the templates' life.
    private const uint HeaderRootLife = 4096;
    public const uint HeaderValueRoutes = 8192;
    // #376: per template its name (u8 length, UTF-8), last before the identity (8192, the value routes, comes before it).
    private const uint HeaderGroupNames = 16384;
    // #419: the effect's warm-up, f64 seconds and u16 steps per second (kLbPackageHeaderWarmup).
    private const uint HeaderWarmup = 262144;
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);

    public static byte[] Serialize(SpawnableGroupPackage package)
    {
        ArgumentNullException.ThrowIfNull(package);
        ValidateHierarchy(package.Templates);
        RejectUnsupportedTopology(package.RootGpuContainers, package.RootGpuPrograms, package.Templates);
        package = ExtractLibraries(package, out var libraries);

        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, System.Text.Encoding.UTF8, leaveOpen: true);
        writer.Write(Magic);
        writer.Write(FormatVersion);
        writer.Write(HeaderSize);
        writer.Write(0L);
        writer.Write(package.Version);
        FixedStepSettings.Validate(package.FixedStepRate, package.FixedStepMaxSteps);
        var bodies = BodyIndices(package.Templates);
        writer.Write((package.AssetId == Guid.Empty ? 0u : HeaderAssetId) | (package.FixedStepRate == 0 ? 0u : HeaderFixedStep) |
            (package.Templates.Any(template => template.EndWhenIdle) ? HeaderTemplateEndWhenIdle : 0u) |
            (bodies.Any(index => index != OwnBody) ? HeaderTemplateBodies : 0u) |
            (package.Dependencies.Count == 0 ? 0u : HeaderDependencies) | (HasSeeds(package) ? HeaderSeeds : 0u) |
            (package.SeedSource == SeedSource.Shared ? HeaderSeedShared : 0u) | (package.SeedSource == SeedSource.TrulyRandom ? HeaderSeedTrulyRandom : 0u) |
            (package.SystemSeeds.Count == 0 ? 0u : HeaderSystemSeeds) | (package.TakesTrulyRandom || HasTrulyRandom(package.SystemSeeds, package.Templates) ? HeaderTakesTrulyRandom : 0u) |
            (package.TakesSharedSeed || package.SeedSource == SeedSource.Shared ? HeaderTakesShared : 0u) |
            (libraries.Count == 0 ? 0u : HeaderLibraries) | (package.CostWeight == 0 ? 0u : HeaderCostWeight) |
            (package.Templates.Any(template => template.InstanceMatrixInput is not null) ? HeaderInstanceMatrix : 0u) |
            (package.RootGpuLifetime is null ? 0u : HeaderRootGpuLifetime) |
            (package.GlobalGameIo.Count == 0 ? 0u : HeaderGlobalGameIo) |
            (package.Templates.Any(template => TemplateLife(template) != 0) ? HeaderTemplateLife : 0u) |
            (package.RootLifeNodeId is null ? 0u : HeaderRootLife) |
            (package.RootTrailSeconds == 0 ? 0u : HeaderRootTrail) |
            (package.ValueRoutes.Count == 0 ? 0u : HeaderValueRoutes) |
            (package.Templates.Any(template => template.Name.Length != 0) ? HeaderGroupNames : 0u) |
            (package.WarmupTime == 0 ? 0u : HeaderWarmup) | (package.UsesFeatureLevels ? HeaderFeatureLevels : 0u) |
            (package.Templates.Any(template => template.PausedBy is not null) ? HeaderPauses : 0u));
        if (package.TargetEngine.Length > 64 || package.TargetEngine.Any(char.IsControl))
            throw new InvalidDataException("Invalid package target engine.");
        WriteString(writer, package.TargetEngine);

        writer.Write(package.AutoDestroyWhenIdle);
        writer.Write(package.HasDeferredSignals);
        writer.Write(package.HasChildDeferredSignals);
        WriteOptionalGuid(writer, package.OnStartNodeId);
        WriteOptionalGuid(writer, package.OnDestroyNodeId);
        WriteGameIoPorts(writer, package.GameIoPorts);
        WriteBlob(writer, package.ParentBytecode);

        WriteCount(writer, package.Templates.Count);
        for (var index = 0; index < package.Templates.Count; index++)
            WriteTemplate(writer, package.Templates[index], bodies[index] != OwnBody);

        WriteCount(writer, package.DestroyRoutes.Count);
        foreach (var route in package.DestroyRoutes)
        {
            WriteGuid(writer, route.SourceContainerId);
            WriteGuid(writer, route.TargetContainerId);
            WriteOptionalGuid(writer, route.DelayNodeId);
            WriteCaptures(writer, route.Captures);
        }

        WriteCount(writer, package.SignalRoutes.Count);
        foreach (var route in package.SignalRoutes)
        {
            WriteGuid(writer, route.SourceContainerId);
            WriteGuid(writer, route.SourceNodeId);
            WriteGuid(writer, route.TargetNodeId);
        }
        WriteBlob(writer, package.RootRenderConfiguration);
        WriteBlob(writer, package.RootGpuPrograms);
        WriteBlob(writer, package.CpuPrograms);
        for (var index = 0; index < package.Templates.Count; index++)
        {
            WriteOptionalGuid(writer, package.Templates[index].ParentContainerId);
            WriteBlob(writer, bodies[index] != OwnBody ? [] : package.Templates[index].CpuPrograms);
        }
        writer.Write(package.DynamicEmissionKeepAlive);
        foreach (var template in package.Templates)
            writer.Write(template.DynamicEmissionKeepAlive);
        if (package.FixedStepRate != 0)
        {
            writer.Write((ushort)package.FixedStepRate);
            writer.Write((byte)package.FixedStepMaxSteps);
        }
        if (package.Templates.Any(template => template.EndWhenIdle))
            foreach (var template in package.Templates)
                writer.Write(template.EndWhenIdle);
        if (bodies.Any(index => index != OwnBody))
            foreach (var index in bodies)
                writer.Write(index);
        if (package.Dependencies.Count != 0) WriteDependencies(writer, package.Dependencies);
        if (libraries.Count != 0) WriteLibraries(writer, libraries);
        if (HasSeeds(package))
        {
            writer.Write(package.Seed);
            foreach (var template in package.Templates)
            {
                writer.Write((byte)(template.Seed?.Source ?? SystemSeedSource.Effect));
                if (template.Seed is { Source: SystemSeedSource.Fixed } seed) writer.Write(seed.Number);
            }
        }
        if (package.CostWeight != 0) writer.Write(package.CostWeight);
        if (package.Templates.Any(template => template.InstanceMatrixInput is not null))
            foreach (var template in package.Templates)
                writer.Write(template.InstanceMatrixInput is { } row ? checked((ushort)row) : NoInstanceMatrix);
        if (package.RootGpuLifetime is { } gpuLifetime) WriteGpuLifetime(writer, gpuLifetime);
        if (package.GlobalGameIo.Count > 0) WriteGlobals(writer, package.GlobalGameIo, package.GameIoPorts);
        if (package.Templates.Any(template => TemplateLife(template) != 0))
            foreach (var template in package.Templates)
            {
                writer.Write(TemplateLife(template));
                if (template.GpuLifetime is { } templateGpu) WriteGpuLifetime(writer, templateGpu);
                if (template.OnDestroyNodeId is { } onDestroy) WriteGuid(writer, onDestroy);
                if (template.TrailSeconds != 0) writer.Write(template.TrailSeconds);
            }
        if (package.RootLifeNodeId is { } rootLife) WriteGuid(writer, rootLife);
        if (package.RootTrailSeconds != 0) writer.Write(package.RootTrailSeconds);
        if (package.ValueRoutes.Count != 0) WriteValueRoutes(writer, package.ValueRoutes, package.Templates);
        if (package.Templates.Any(template => template.Name.Length != 0))
            foreach (var template in package.Templates)
            {
                var name = System.Text.Encoding.UTF8.GetBytes(StoredName(template.Name));
                writer.Write((byte)name.Length);
                writer.Write(name);
            }
        if (package.WarmupTime != 0)
        {
            WarmupSettings.RequireSteps(package.WarmupTime, package.WarmupFps, package.FixedStepRate);
            writer.Write(package.WarmupTime);
            writer.Write((ushort)package.WarmupFps);
        }
        if (package.SystemSeeds.Count != 0)
        {
            writer.Write((uint)package.SystemSeeds.Count);
            foreach (var system in package.SystemSeeds)
            {
                writer.Write(system.SystemId.ToByteArray(bigEndian: true));
                writer.Write((byte)system.Source);
            }
        }
        if (package.Templates.Any(template => template.PausedBy is not null))
        {
            writer.Write((uint)package.Templates.Count(template => template.PausedBy is not null));
            for (var index = 0; index < package.Templates.Count; index++)
                if (package.Templates[index].PausedBy is { } pause)
                {
                    writer.Write((uint)index);
                    WriteGuid(writer, pause.SourceNodeId);
                    writer.Write(checked((byte)pause.SourceComponent));
                }
        }
        if (package.AssetId != Guid.Empty) WriteGuid(writer, package.AssetId);

        writer.Flush();
        if (stream.Length > MaximumPackageBytes)
            throw new InvalidDataException("The effect is too large: at most 512 MiB." + LimitRegistry.Cite("package-size"));
        stream.Position = 8;
        writer.Write(stream.Length);
        writer.Flush();
        return stream.ToArray();
    }

    private static byte TemplateLife(SpawnableTemplate template) => (byte)(
        (template.GpuLifetime is null ? 0 : TemplateLifeGpuLifetime) | (template.OnDestroyNodeId is null ? 0 : TemplateLifeOnDestroy) |
        (template.TrailSeconds == 0 ? 0 : TemplateLifeTrail) |
        (template.OwnFields ? TemplateLifeOwnFields | (template.FieldsAtMatrix ? TemplateLifeFieldsAtMatrix : 0) : 0));

    private static void WriteGpuLifetime(BinaryWriter writer, PackageGpuLifetime life)
    {
        writer.Write(life.Seconds);
        writer.Write(life.Known);
        writer.Write(life.FinishSeconds);
        writer.Write(life.FinishKnown);
    }

    /// <summary>#376: a group's name as a package stores it: at most 255 bytes of UTF-8, cut between two characters,
    /// without control characters.</summary>
    internal static string StoredName(string name)
    {
        var text = new System.Text.StringBuilder();
        var bytes = 0;
        foreach (var rune in name.Trim().EnumerateRunes()) // half a surrogate pair comes as U+FFFD
        {
            var kept = System.Text.Rune.IsControl(rune) ? new System.Text.Rune(' ') : rune;
            if ((bytes += kept.Utf8SequenceLength) > byte.MaxValue) break;
            text.Append(kept);
        }
        return text.ToString();
    }

    private static string ReadName(BinaryReader reader)
    {
        var length = reader.ReadByte();
        var bytes = reader.ReadBytes(length);
        if (bytes.Length != length) throw new EndOfStreamException();
        try
        {
            var name = StrictUtf8.GetString(bytes);
            return bytes.Any(value => value < 0x20) ? throw new InvalidDataException("Invalid Spawnable Group name.") : name;
        }
        catch (DecoderFallbackException ex) { throw new InvalidDataException("Invalid Spawnable Group name.", ex); }
    }

    private static double ReadTrail(BinaryReader reader) => reader.ReadDouble() is var seconds && double.IsFinite(seconds) && seconds > 0
        ? seconds : throw new InvalidDataException("Invalid Trail length.");

    private static PackageGpuLifetime ReadGpuLifetime(BinaryReader reader)
    {
        var life = new PackageGpuLifetime(reader.ReadDouble(), ReadBoolean(reader), reader.ReadDouble(), ReadBoolean(reader));
        if (!double.IsFinite(life.Seconds) || life.Seconds < 0 || !double.IsFinite(life.FinishSeconds) || life.FinishSeconds < 0)
            throw new InvalidDataException("Invalid package GPU lifetime.");
        return life;
    }

    public static SpawnableGroupPackage Deserialize(ReadOnlySpan<byte> bytes)
    {
        if (bytes.Length < HeaderSize || bytes.Length > MaximumPackageBytes)
            throw new InvalidDataException("Invalid Spawnable binary package size.");
        if (!bytes[..4].SequenceEqual(Magic))
            throw new InvalidDataException("Invalid Spawnable binary package signature.");
        try { return DeserializePayload(bytes); }
        catch (EndOfStreamException ex) { throw new InvalidDataException("Truncated Spawnable binary package.", ex); }
        catch (JsonException ex) { throw new InvalidDataException("Invalid GPU container metadata.", ex); }
    }

    private static SpawnableGroupPackage DeserializePayload(ReadOnlySpan<byte> bytes)
    {
        using var stream = new MemoryStream(bytes.ToArray(), writable: false);
        using var reader = new BinaryReader(stream, System.Text.Encoding.UTF8, leaveOpen: true);
        _ = reader.ReadBytes(4);
        var formatVersion = reader.ReadUInt16();
        if (formatVersion != FormatVersion || reader.ReadUInt16() != HeaderSize)
            throw new InvalidDataException("Unsupported Spawnable binary package format.");
        if (reader.ReadInt64() != bytes.Length)
            throw new InvalidDataException("Spawnable binary package length mismatch.");
        var packageVersion = reader.ReadInt32();
        var headerFlags = reader.ReadUInt32();
        if (packageVersion != SpawnableGroupPackage.FormatVersion || (headerFlags & ~(HeaderAssetId | HeaderFixedStep | HeaderTemplateEndWhenIdle | HeaderTemplateBodies | HeaderDependencies | HeaderSeeds | HeaderSeedShared | HeaderSeedTrulyRandom | HeaderTakesShared | HeaderLibraries | HeaderCostWeight | HeaderInstanceMatrix | HeaderRootGpuLifetime | HeaderGlobalGameIo | HeaderTemplateLife | HeaderRootLife | HeaderValueRoutes | HeaderGroupNames | HeaderWarmup | HeaderSystemSeeds | HeaderTakesTrulyRandom | HeaderFeatureLevels | HeaderPauses | HeaderRootTrail)) != 0)
            throw new InvalidDataException("Unsupported or malformed Spawnable package metadata.");

        var targetEngine = ReadString(reader);
        if (targetEngine.Length > 64) throw new InvalidDataException("Invalid package target engine.");
        var autoDestroyWhenIdle = ReadBoolean(reader);
        var hasDeferredSignals = ReadBoolean(reader);
        var hasChildDeferredSignals = ReadBoolean(reader);
        var onStartNodeId = ReadOptionalGuid(reader);
        var onDestroyNodeId = ReadOptionalGuid(reader);
        var gameIoPorts = ReadGameIoPorts(reader);
        var parentBytecode = ReadBlob(reader);

        var templates = new SpawnableTemplate[ReadCount(reader)];
        for (var index = 0; index < templates.Length; index++)
            templates[index] = ReadTemplate(reader);

        var destroyRoutes = new SpawnableDestroyRoute[ReadCount(reader)];
        for (var index = 0; index < destroyRoutes.Length; index++)
        {
            var sourceContainerId = ReadGuid(reader);
            var targetContainerId = ReadGuid(reader);
            var delayNodeId = ReadOptionalGuid(reader);
            destroyRoutes[index] = new(sourceContainerId, targetContainerId, ReadCaptures(reader), delayNodeId);
        }
        var signalRoutes = new SpawnableSignalRoute[ReadCount(reader)];
        for (var index = 0; index < signalRoutes.Length; index++)
            signalRoutes[index] = new(ReadGuid(reader), ReadGuid(reader), ReadGuid(reader));

        var rootRenderConfiguration = ReadBlob(reader);
        var rootGpuPrograms = ReadBlob(reader);
        var cpuPrograms = ReadBlob(reader);
        for (var index = 0; index < templates.Length; index++)
        {
            var parentContainerId = ReadOptionalGuid(reader);
            var templateCpuPrograms = ReadBlob(reader);
            templates[index] = templates[index] with
            {
                ParentContainerId = parentContainerId,
                CpuPrograms = templateCpuPrograms
            };
        }
        var dynamicEmissionKeepAlive = ReadBoolean(reader);
        for (var index = 0; index < templates.Length; index++)
            templates[index] = templates[index] with { DynamicEmissionKeepAlive = ReadBoolean(reader) };
        var (fixedStepRate, fixedStepMaxSteps) = (0, FixedStepSettings.DefaultMaxSteps);
        if ((headerFlags & HeaderFixedStep) != 0)
        {
            (fixedStepRate, fixedStepMaxSteps) = (reader.ReadUInt16(), reader.ReadByte());
            if (fixedStepRate == 0) throw new InvalidDataException("Invalid fixed step metadata.");
            FixedStepSettings.Validate(fixedStepRate, fixedStepMaxSteps);
        }
        if ((headerFlags & HeaderTemplateEndWhenIdle) != 0)
        {
            for (var index = 0; index < templates.Length; index++)
                templates[index] = templates[index] with { EndWhenIdle = ReadBoolean(reader) };
            if (!templates.Any(template => template.EndWhenIdle))
                throw new InvalidDataException("Invalid template end-when-idle metadata.");
        }
        if ((headerFlags & HeaderTemplateBodies) != 0)
        {
            var bodies = new ushort[templates.Length];
            for (var index = 0; index < templates.Length; index++) bodies[index] = reader.ReadUInt16();
            if (bodies.All(index => index == OwnBody)) throw new InvalidDataException("Invalid template body metadata.");
            for (var index = 0; index < templates.Length; index++)
            {
                var template = templates[index];
                var empty = template.Bytecode.Length == 0 && template.RenderConfiguration.Length == 0 &&
                    template.GpuPrograms.Length == 0 && template.CpuPrograms.Length == 0;
                if (bodies[index] == OwnBody)
                {
                    if (template.Bytecode.Length == 0) throw new InvalidDataException("Invalid template body metadata.");
                    continue;
                }
                if (bodies[index] >= index || bodies[index] != OwnBody && bodies[bodies[index]] != OwnBody || !empty)
                    throw new InvalidDataException("Invalid template body metadata.");
                var body = templates[bodies[index]];
                templates[index] = template with
                {
                    Bytecode = body.Bytecode, RenderConfiguration = body.RenderConfiguration,
                    GpuPrograms = body.GpuPrograms, CpuPrograms = body.CpuPrograms
                };
            }
        }
        var dependencies = (headerFlags & HeaderDependencies) != 0 ? ReadDependencies(reader) : [];
        var libraries = (headerFlags & HeaderLibraries) != 0 ? ReadLibraries(reader) : null;
        var seedSource = (headerFlags & (HeaderSeedShared | HeaderSeedTrulyRandom)) switch
        {
            0 => SeedSource.Fixed,
            HeaderSeedShared when (headerFlags & HeaderTakesShared) != 0 => SeedSource.Shared,
            HeaderSeedTrulyRandom => SeedSource.TrulyRandom,
            _ => throw new InvalidDataException("Invalid package seed source.")
        };
        var seed = 0u;
        if ((headerFlags & HeaderSeeds) != 0)
        {
            seed = reader.ReadUInt32();
            for (var index = 0; index < templates.Length; index++)
                templates[index] = templates[index] with
                {
                    Seed = (SystemSeedSource)reader.ReadByte() switch
                    {
                        SystemSeedSource.Effect => null,
                        SystemSeedSource.Fixed => new(SystemSeedSource.Fixed, reader.ReadUInt32()),
                        SystemSeedSource.TrulyRandom => new(SystemSeedSource.TrulyRandom),
                        _ => throw new InvalidDataException("Invalid package seeds.")
                    }
                };
            if (seed == 0 && templates.All(template => template.Seed is null)) throw new InvalidDataException("Invalid package seeds.");
        }
        var costWeight = (headerFlags & HeaderCostWeight) != 0 ? reader.ReadUInt64() : 0ul;
        if ((headerFlags & HeaderCostWeight) != 0 && costWeight == 0)
            throw new InvalidDataException("Invalid package cost weight.");
        if ((headerFlags & HeaderInstanceMatrix) != 0)
            for (var index = 0; index < templates.Length; index++)
            {
                var row = reader.ReadUInt16();
                if (row == NoInstanceMatrix) continue;
                var inputs = templates[index].Inputs;
                if (row + 4 > inputs.Count || Enumerable.Range(row, 4).Any(item => inputs[item].Width != 4))
                    throw new InvalidDataException("Invalid template Instance Matrix.");
                templates[index] = templates[index] with { InstanceMatrixInput = row };
            }
        var rootGpuLifetime = (headerFlags & HeaderRootGpuLifetime) != 0 ? ReadGpuLifetime(reader) : null;
        var globals = (headerFlags & HeaderGlobalGameIo) != 0 ? ReadGlobals(reader, gameIoPorts) : [];
        if ((headerFlags & HeaderTemplateLife) != 0)
        {
            for (var index = 0; index < templates.Length; index++)
            {
                var fields = reader.ReadByte();
                if ((fields & ~TemplateLifeBits) != 0 || (fields & (TemplateLifeOwnFields | TemplateLifeFieldsAtMatrix)) == TemplateLifeFieldsAtMatrix) throw new InvalidDataException("Invalid template life metadata.");
                if ((fields & TemplateLifeGpuLifetime) != 0) templates[index] = templates[index] with { GpuLifetime = ReadGpuLifetime(reader) };
                if ((fields & TemplateLifeOnDestroy) != 0) templates[index] = templates[index] with { OnDestroyNodeId = ReadGuid(reader) };
                if ((fields & TemplateLifeTrail) != 0) templates[index] = templates[index] with { TrailSeconds = ReadTrail(reader) };
                if ((fields & TemplateLifeOwnFields) != 0) templates[index] = templates[index] with { OwnFields = true, FieldsAtMatrix = (fields & TemplateLifeFieldsAtMatrix) != 0 };
            }
            if (templates.All(template => TemplateLife(template) == 0)) throw new InvalidDataException("Invalid template life metadata.");
        }
        Guid? rootLifeNodeId = (headerFlags & HeaderRootLife) != 0 ? ReadGuid(reader) : null;
        if (rootLifeNodeId == Guid.Empty) throw new InvalidDataException("Invalid effect Life Time.");
        var rootTrailSeconds = (headerFlags & HeaderRootTrail) != 0 ? ReadTrail(reader) : 0;
        var valueRoutes = (headerFlags & HeaderValueRoutes) != 0 ? ReadValueRoutes(reader, templates) : [];
        if ((headerFlags & HeaderGroupNames) != 0)
        {
            for (var index = 0; index < templates.Length; index++) templates[index] = templates[index] with { Name = ReadName(reader) };
            if (templates.All(template => template.Name.Length == 0)) throw new InvalidDataException("Invalid Spawnable Group names.");
        }
        var (warmupTime, warmupFps) = (0d, WarmupSettings.DefaultFps);
        if ((headerFlags & HeaderWarmup) != 0)
        {
            (warmupTime, warmupFps) = (reader.ReadDouble(), reader.ReadUInt16());
            if (warmupTime == 0) throw new InvalidDataException("Invalid package warm-up.");
            WarmupSettings.RequireSteps(warmupTime, warmupFps, fixedStepRate);
        }
        PackageSystemSeed[] systemSeeds = [];
        if ((headerFlags & HeaderSystemSeeds) != 0)
        {
            var systemCount = reader.ReadUInt32();
            if (systemCount == 0 || systemCount > (stream.Length - stream.Position) / 17) throw new InvalidDataException("Invalid package system seeds.");
            systemSeeds = new PackageSystemSeed[systemCount];
            for (var index = 0; index < systemSeeds.Length; index++)
                systemSeeds[index] = new(new Guid(reader.ReadBytes(16), bigEndian: true), (SystemSeedSource)reader.ReadByte());
            if (systemSeeds.Any(system => system.Source is not (SystemSeedSource.Fixed or SystemSeedSource.TrulyRandom)) ||
                systemSeeds.Select(system => system.SystemId).Distinct().Count() != systemSeeds.Length ||
                !SystemSeedLowering.Sorted(systemSeeds).SequenceEqual(systemSeeds))
                throw new InvalidDataException("Invalid package system seeds.");
        }
        if ((headerFlags & HeaderTakesTrulyRandom) == 0 && HasTrulyRandom(systemSeeds, templates))
            throw new InvalidDataException("Invalid package system seeds.");
        if ((headerFlags & HeaderPauses) != 0)
        {
            var pauseCount = reader.ReadUInt32();
            if (pauseCount == 0 || pauseCount > templates.Length) throw new InvalidDataException("Invalid package pauses.");
            for (var (at, after) = (0u, -1L); at < pauseCount; at++)
            {
                var index = reader.ReadUInt32();
                var source = ReadGuid(reader);
                var component = reader.ReadByte();
                if (index <= after || index >= templates.Length || source == Guid.Empty || component > 3) throw new InvalidDataException("Invalid package pauses.");
                templates[index] = templates[index] with { PausedBy = new(source, component) };
                after = index;
            }
        }
        var assetId = (headerFlags & HeaderAssetId) != 0 ? ReadGuid(reader) : Guid.Empty;
        if ((headerFlags & HeaderAssetId) != 0 && assetId == Guid.Empty)
            throw new InvalidDataException("Invalid package asset identity.");
        if (stream.Position != stream.Length)
            throw new InvalidDataException("Unexpected trailing data in Spawnable binary package.");
        ValidateHierarchy(templates);
        var package = new SpawnableGroupPackage(parentBytecode, Array.AsReadOnly(templates))
        {
            TargetEngine = targetEngine,
            AssetId = assetId,
            Dependencies = dependencies,
            Seed = seed,
            SeedSource = seedSource,
            SystemSeeds = systemSeeds,
            UsesFeatureLevels = (headerFlags & HeaderFeatureLevels) != 0,
            TakesSharedSeed = (headerFlags & HeaderTakesShared) != 0,
            TakesTrulyRandom = (headerFlags & HeaderTakesTrulyRandom) != 0,
            CostWeight = costWeight,
            RootGpuLifetime = rootGpuLifetime,
            RootLifeNodeId = rootLifeNodeId,
            RootTrailSeconds = rootTrailSeconds,
            AutoDestroyWhenIdle = autoDestroyWhenIdle,
            HasDeferredSignals = hasDeferredSignals,
            HasChildDeferredSignals = hasChildDeferredSignals,
            OnStartNodeId = onStartNodeId,
            OnDestroyNodeId = onDestroyNodeId,
            GameIoPorts = Array.AsReadOnly(gameIoPorts),
            GlobalGameIo = globals,
            DestroyRoutes = Array.AsReadOnly(destroyRoutes),
            SignalRoutes = Array.AsReadOnly(signalRoutes),
            ValueRoutes = valueRoutes,
            RootRenderConfiguration = rootRenderConfiguration,
            RootGpuPrograms = rootGpuPrograms,
            CpuPrograms = cpuPrograms,
            DynamicEmissionKeepAlive = dynamicEmissionKeepAlive,
            FixedStepRate = fixedStepRate,
            WarmupTime = warmupTime,
            WarmupFps = warmupFps,
            FixedStepMaxSteps = fixedStepMaxSteps
        };
        // #589: the blocks are JSON again, with the numbers of the library in place, for the tools.
        return ExpandLibraries(package, libraries ?? []);
    }

    private static void RejectUnsupportedTopology(IReadOnlyList<GraphNodeSnapshot> root, byte[] rootPrograms,
        IReadOnlyList<SpawnableTemplate> templates)
    {
        ValidateScope(root, rootPrograms);
        foreach (var template in templates) ValidateScope(template.GpuContainers, template.GpuPrograms);

        static void ValidateScope(IReadOnlyList<GraphNodeSnapshot> nodes, byte[] payload)
        {
            foreach (var node in nodes)
            {
                if (node is null) throw new InvalidDataException("Invalid GPU container metadata.");
            }
            if (payload.Length == 0) return;
            try
            {
                using var document = JsonDocument.Parse(payload);
                // The experimental GPU ribbon carrier was removed in #82 W6-2.
                if (document.RootElement.ValueKind == JsonValueKind.Object &&
                    document.RootElement.TryGetProperty("ribbonPrograms", out _))
                    throw new InvalidDataException("The experimental GPU Ribbon payload is no longer supported.");
            }
            catch (JsonException) { } // not JSON, so not the removed GPU ribbon payload
        }
    }

    /// <summary>#180: for each template, the earlier template whose body it repeats byte for byte, or OwnBody.</summary>
    private static ushort[] BodyIndices(IReadOnlyList<SpawnableTemplate> templates)
    {
        var result = new ushort[templates.Count];
        for (var index = 0; index < templates.Count; index++)
        {
            result[index] = OwnBody;
            for (var earlier = 0; earlier < index && index < OwnBody; earlier++)
                if (result[earlier] == OwnBody && SameBody(templates[earlier], templates[index]))
                {
                    result[index] = (ushort)earlier;
                    break;
                }
        }
        return result;
    }

    private static bool SameBody(SpawnableTemplate left, SpawnableTemplate right) =>
        left.Bytecode.AsSpan().SequenceEqual(right.Bytecode) &&
        left.RenderConfiguration.AsSpan().SequenceEqual(right.RenderConfiguration) &&
        left.GpuPrograms.AsSpan().SequenceEqual(right.GpuPrograms) && // the block: it has the ids of the containers too
        left.CpuPrograms.AsSpan().SequenceEqual(right.CpuPrograms);

    private static void WriteTemplate(BinaryWriter writer, SpawnableTemplate template, bool sharedBody)
    {
        WriteGuid(writer, template.ContainerId);
        WriteGuid(writer, template.SignalTypeId);
        WriteBlob(writer, sharedBody ? [] : template.Bytecode);
        WriteBlob(writer, sharedBody ? [] : template.RenderConfiguration);
        WriteBlob(writer, sharedBody ? [] : template.GpuPrograms);

        WriteCount(writer, template.Inputs.Count);
        foreach (var input in template.Inputs)
        {
            if (input.Width is < 1 or > 4)
                throw new InvalidDataException("Invalid Spawnable input width.");
            WriteString(writer, input.PortId);
            WriteGuid(writer, input.TemplateNodeId);
            WriteString(writer, input.PortType);
            writer.Write(input.Width);
            writer.Write(input.IsColor);
            writer.Write(input.IsLive);
        }

        WriteOptionalRecords(writer, template.Outputs, (output) =>
        {
            WriteString(writer, output.PortId);
            WriteGuid(writer, output.TemplateNodeId);
            WriteString(writer, output.PortType);
        });
        WriteOptionalRecords(writer, template.LiveInputs, capture => WriteCapture(writer, capture));
        WriteOptionalRecords(writer, template.CapturedInputs, capture => WriteCapture(writer, capture));
        WriteOptionalRecords(writer, template.SignalInputs, signal => WriteSignalPort(writer, signal));
        WriteOptionalRecords(writer, template.SignalOutputs, signal => WriteSignalPort(writer, signal));

        writer.Write(template.Lifecycle is not null);
        if (template.Lifecycle is { } lifecycle)
        {
            WriteOptionalGuid(writer, lifecycle.OnStartNodeId);
            WriteOptionalGuid(writer, lifecycle.LifeNodeId);
            WriteOptionalGuid(writer, lifecycle.OwnerDestroyNodeId);
        }
    }

    private static SpawnableTemplate ReadTemplate(BinaryReader reader)
    {
        var containerId = ReadGuid(reader);
        var signalTypeId = ReadGuid(reader);
        var bytecode = ReadBlob(reader);
        var renderConfiguration = ReadBlob(reader);
        var gpuPrograms = ReadBlob(reader); // the block, until ExpandLibraries reads it

        var inputs = new SpawnableInput[ReadCount(reader)];
        for (var index = 0; index < inputs.Length; index++)
        {
            var portId = ReadString(reader);
            var templateNodeId = ReadGuid(reader);
            var portType = ReadString(reader);
            var width = reader.ReadInt32();
            if (width is < 1 or > 4) throw new InvalidDataException("Invalid Spawnable input width.");
            inputs[index] = new(portId, templateNodeId, portType, width, ReadBoolean(reader), ReadBoolean(reader));
        }

        var outputs = ReadOptionalRecords(reader, () =>
            new SpawnableOutput(ReadString(reader), ReadGuid(reader), ReadString(reader)));
        var liveInputs = ReadOptionalRecords(reader, () => ReadCapture(reader));
        var capturedInputs = ReadOptionalRecords(reader, () => ReadCapture(reader));
        var signalInputs = ReadOptionalRecords(reader, () => ReadSignalPort(reader));
        var signalOutputs = ReadOptionalRecords(reader, () => ReadSignalPort(reader));
        SpawnableLifecycle? lifecycle = null;
        if (ReadBoolean(reader))
            lifecycle = new(ReadOptionalGuid(reader), ReadOptionalGuid(reader), ReadOptionalGuid(reader));

        return new(containerId, signalTypeId, bytecode, Array.AsReadOnly(inputs), renderConfiguration,
            [], lifecycle, outputs, liveInputs, capturedInputs, signalInputs, signalOutputs) { GpuPrograms = gpuPrograms };
    }

    private static void ValidateHierarchy(IReadOnlyList<SpawnableTemplate> templates)
    {
        var byId = new Dictionary<Guid, SpawnableTemplate>();
        foreach (var template in templates)
        {
            if (template.ContainerId == Guid.Empty || !byId.TryAdd(template.ContainerId, template))
                throw new InvalidDataException("Spawnable template IDs must be nonempty and unique.");
        }
        foreach (var template in templates)
        {
            if (template.ParentContainerId is not { } parentId) continue;
            if (parentId == template.ContainerId || !byId.ContainsKey(parentId))
                throw new InvalidDataException("A Spawnable template has an invalid parent container reference.");
        }

        foreach (var template in templates)
        {
            var visiting = new HashSet<Guid>();
            var cursor = template.ContainerId;
            var depth = 0;
            while (true)
            {
                if (!visiting.Add(cursor))
                    throw new InvalidDataException("Spawnable template ownership contains a cycle.");
                if (++depth > 12)
                    throw new InvalidDataException("The Spawnable template hierarchy is too deep.");
                if (byId[cursor].ParentContainerId is not { } parent) break;
                cursor = parent;
            }
        }
    }

    private static void WriteGameIoPorts(BinaryWriter writer, IReadOnlyList<GameIoPort> ports)
    {
        WriteCount(writer, ports.Count);
        foreach (var port in ports)
        {
            if ((byte)port.Kind > (byte)GameIoPortKind.OwnerMatrix || port.Width is < 0 or > 16)
                throw new InvalidDataException("Invalid Game I/O descriptor.");
            WriteGuid(writer, port.NodeId);
            WriteString(writer, port.Name);
            writer.Write((byte)port.Kind);
            writer.Write(port.Width);
            writer.Write(port.IsColor);
            if (port.RuntimeNodeIds is null) writer.Write(-1);
            else
            {
                WriteCount(writer, port.RuntimeNodeIds.Count);
                foreach (var nodeId in port.RuntimeNodeIds) WriteGuid(writer, nodeId);
            }
        }
    }

    private static GameIoPort[] ReadGameIoPorts(BinaryReader reader)
    {
        var ports = new GameIoPort[ReadCount(reader)];
        for (var index = 0; index < ports.Length; index++)
        {
            var nodeId = ReadGuid(reader);
            var name = ReadString(reader);
            var kind = reader.ReadByte();
            if (kind > (byte)GameIoPortKind.OwnerMatrix) throw new InvalidDataException("Invalid Game I/O port kind.");
            var width = reader.ReadInt32();
            if (width is < 0 or > 16) throw new InvalidDataException("Invalid Game I/O port width.");
            var isColor = ReadBoolean(reader);
            var runtimeCount = reader.ReadInt32();
            if (runtimeCount < -1 || runtimeCount > MaximumMetadataItems)
                throw new InvalidDataException("Invalid Game I/O runtime node count.");
            Guid[]? runtimeNodeIds = null;
            if (runtimeCount >= 0)
            {
                runtimeNodeIds = new Guid[runtimeCount];
                for (var node = 0; node < runtimeCount; node++) runtimeNodeIds[node] = ReadGuid(reader);
            }
            ports[index] = new(nodeId, name, (GameIoPortKind)kind, width, isColor,
                runtimeNodeIds is null ? null : Array.AsReadOnly(runtimeNodeIds));
        }
        return ports;
    }

    private static void WriteCaptures(BinaryWriter writer, IReadOnlyList<SpawnableRouteCapture> captures)
    {
        WriteCount(writer, captures.Count);
        foreach (var capture in captures) WriteCapture(writer, capture);
    }

    private static SpawnableRouteCapture[] ReadCaptures(BinaryReader reader)
    {
        var captures = new SpawnableRouteCapture[ReadCount(reader)];
        for (var index = 0; index < captures.Length; index++) captures[index] = ReadCapture(reader);
        return captures;
    }

    private static void WriteCapture(BinaryWriter writer, SpawnableRouteCapture capture)
    {
        if (capture.Width is < 1 or > 4 || capture.SourceComponent is < 0 or > 3 ||
            capture.SourceComponent + capture.Width > 4)
            throw new InvalidDataException("Invalid Destroy capture mapping.");
        WriteGuid(writer, capture.TargetNodeId);
        writer.Write(capture.Width);
        WriteOptionalGuid(writer, capture.SourceContainerId);
        WriteGuid(writer, capture.SourceNodeId);
        writer.Write(capture.SourceComponent);
    }

    private static SpawnableRouteCapture ReadCapture(BinaryReader reader)
    {
        var target = ReadGuid(reader);
        var width = reader.ReadInt32();
        if (width is < 1 or > 4) throw new InvalidDataException("Invalid Destroy capture width.");
        var sourceContainer = ReadOptionalGuid(reader);
        var sourceNode = ReadGuid(reader);
        var component = reader.ReadInt32();
        if (component is < 0 or > 3 || component + width > 4)
            throw new InvalidDataException("Invalid Destroy capture component.");
        return new(target, width, sourceContainer, sourceNode, component);
    }

    private static void WriteSignalPort(BinaryWriter writer, SpawnableSignalPort signal)
    {
        WriteString(writer, signal.PortId);
        WriteGuid(writer, signal.TemplateNodeId);
        WriteGuid(writer, signal.ProxyNodeId);
    }

    private static SpawnableSignalPort ReadSignalPort(BinaryReader reader) =>
        new(ReadString(reader), ReadGuid(reader), ReadGuid(reader));

    private static void WriteOptionalRecords<T>(BinaryWriter writer, IReadOnlyList<T>? records, Action<T> write)
    {
        writer.Write(records is not null);
        if (records is null) return;
        WriteCount(writer, records.Count);
        foreach (var record in records) write(record);
    }

    private static IReadOnlyList<T>? ReadOptionalRecords<T>(BinaryReader reader, Func<T> read)
    {
        if (!ReadBoolean(reader)) return null;
        var records = new T[ReadCount(reader)];
        for (var index = 0; index < records.Length; index++) records[index] = read();
        return Array.AsReadOnly(records);
    }

    private static void WriteBlob(BinaryWriter writer, byte[] bytes)
    {
        ArgumentNullException.ThrowIfNull(bytes);
        if (bytes.Length > MaximumBlobBytes || writer.BaseStream.Position > MaximumPackageBytes - bytes.Length - sizeof(int))
            throw new InvalidDataException("The effect is too large: at most 512 MiB, and 256 MiB for one part of it." + LimitRegistry.Cite("package-size"));
        writer.Write(bytes.Length);
        writer.Write(bytes);
    }

    private static byte[] ReadBlob(BinaryReader reader)
    {
        var count = reader.ReadInt32();
        if (count < 0 || count > MaximumBlobBytes || count > reader.BaseStream.Length - reader.BaseStream.Position)
            throw new InvalidDataException("Invalid Spawnable binary package blob length.");
        var bytes = reader.ReadBytes(count);
        if (bytes.Length != count) throw new InvalidDataException("Truncated Spawnable binary package.");
        return bytes;
    }

    private static void WriteString(BinaryWriter writer, string value)
    {
        var bytes = StrictUtf8.GetBytes(value);
        WriteBlob(writer, bytes);
    }

    private static string ReadString(BinaryReader reader)
    {
        var bytes = ReadBlob(reader);
        try { return StrictUtf8.GetString(bytes); }
        catch (DecoderFallbackException ex) { throw new InvalidDataException("Invalid UTF-8 in Spawnable binary package.", ex); }
    }

    private static void WriteOptionalGuid(BinaryWriter writer, Guid? value)
    {
        writer.Write(value.HasValue);
        if (value is { } id) WriteGuid(writer, id);
    }

    private static Guid? ReadOptionalGuid(BinaryReader reader) => ReadBoolean(reader) ? ReadGuid(reader) : null;

    private static void WriteGuid(BinaryWriter writer, Guid value) => writer.Write(value.ToByteArray(bigEndian: true));

    private static Guid ReadGuid(BinaryReader reader)
    {
        var bytes = reader.ReadBytes(16);
        if (bytes.Length != 16) throw new InvalidDataException("Truncated GUID in Spawnable binary package.");
        return new Guid(bytes, bigEndian: true);
    }

    private static void WriteCount(BinaryWriter writer, int count)
    {
        if (count < 0 || count > MaximumMetadataItems)
            throw new InvalidDataException("Spawnable binary package item count exceeds the limit.");
        writer.Write(count);
    }

    private static int ReadCount(BinaryReader reader)
    {
        var count = reader.ReadInt32();
        if (count < 0 || count > MaximumMetadataItems)
            throw new InvalidDataException("Invalid Spawnable binary package item count.");
        return count;
    }

    private static bool ReadBoolean(BinaryReader reader)
    {
        var value = reader.ReadByte();
        return value switch
        {
            0 => false,
            1 => true,
            _ => throw new InvalidDataException("Invalid boolean in Spawnable binary package.")
        };
    }
}
