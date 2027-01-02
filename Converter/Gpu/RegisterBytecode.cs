using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

// GpuInstructionOpcode: GpuInstructionOpcode.generated.cs (from Editor/Assets/Vm/Operations.json, #291).
// GpuAttributeSlot: GpuLayout.generated.cs (from Editor/Assets/Gpu/Layout.json, #291).
public enum GpuUniformSlot : uint
{
    DeltaTime = 0, Time = 1, EmitterPosition = 2,
    EmitterRow0 = 3, EmitterRow1 = 4, EmitterRow2 = 5, EmitterRow3 = 6,
    EmitterDeltaRow0 = 7, EmitterDeltaRow1 = 8, EmitterDeltaRow2 = 9, EmitterDeltaRow3 = 10,
    EmitterDeltaPosition = 11, ParticleIndex = 12,
    // #212, Spawn and Update only: Spawn Index (the place among this step's spawns, -1 in Update).
    SpawnIndex = 13,
    // #562: the Particle ID (GpuBirthNumber): as a Float, and in Spawn as the whole number that is stored.
    BirthNumber = 14,
    WholeBirthNumber = 15,
    // Render stage only: per-view camera rows (effect world space) and the draw rows
    // (simulation space to effect world space), both row-major 4x4.
    ViewRow0 = 13, ViewRow1 = 14, ViewRow2 = 15, ViewRow3 = 16,
    DrawRow0 = 17, DrawRow1 = 18, DrawRow2 = 19, DrawRow3 = 20, SizeScale = 21,
    // #109: the live quality tier as a Float 0..4 in Spawn, Update and Render Graph kernels. Engines pass the
    // gpu-particle / gpu-render-graph constant QualityTier = tier + 1, where 0 means "not provided" and reads as High (2).
    QualityTier = 22,
    // #124, render stage only: the view's projection (Float4, effect space; docs/design/camera-views.md).
    ViewProjection = 23,
    // #128, Spawn and Update: the GPU Particle's Owner Discontinuity inputs, read from FieldMappings rows 16-21
    // (row 0 = Happened, Kind, Distance; row 1 = Offset; rows 2-5 = Delta Matrix rows).
    DiscontinuityHappened = 24, DiscontinuityKind = 25, DiscontinuityDistance = 26, DiscontinuityOffset = 27,
    DiscontinuityDeltaRow0 = 28, DiscontinuityDeltaRow1 = 29, DiscontinuityDeltaRow2 = 30, DiscontinuityDeltaRow3 = 31,
    // #128, render stage of a GPU ribbon's Render Graph only (GpuTopologyRender): the strip point's unit tangent.
    RibbonTangent = 24,
    // #562, a Render Graph that is no ribbon: the Particle ID that Spawn stored (GpuBirthNumber.Keep).
    RenderBirthNumber = 25,
    // #562, any Render Graph of a renderer: the clocks of its scope, by the index of RenderGraphInputSource.Clock.
    Clock0 = 26, Clock4 = 30,
    // Custom Topology only: host inputs 0..31 of the rule graph (TopologyInput0 + k).
    TopologyInput0 = 32,
    // #290 Finish State in Spawn, Update and Render Graph kernels (GpuFinishUniforms), all Float.
    IsFinishing = 64, TimeSinceFinish = 65, FinishProgress = 66
}

public sealed class CompiledRegisterKernel
{
    /// <summary>#225: the bytes of one encoded instruction in the packet (GpuEncodedKernel).</summary>
    public const int InstructionStride = 32;
    public const int HeaderBytes = 64;
    public string KernelId { get; }
    public Guid KernelKey { get; }
    public KernelStage Stage { get; }
    public bool AdvanceDefaultAge { get; }
    public bool HoldsAge { get; }
    /// <summary>#225: the particle that the packet reads and writes.</summary>
    public GpuParticleRecord Record { get; }
    /// <summary>Which rows a particle has (GpuParticleLayout); 0 in one that reads only the points of a ribbon.</summary>
    public uint ParticleLayout => Record.Layout;
    /// <summary>#213: the program's system Seed, header word 15 (the Spawn kernel makes particle Seeds from it).</summary>
    public uint SystemSeed { get; }
    /// <summary>#225: register words per particle in the packet (header word 4), at most GpuEncodedKernel.MaxRegisterWords.</summary>
    public uint RegisterWords => Encoded.RegisterWords;
    /// <summary>#562: it reads other particles by their ID, so a step keeps them first.</summary>
    public bool Remembers => Head.Has(IrUseKind.ReadsOthers);
    /// <summary>What its reads of World Fields may meet. The packet does not hold it, so two effects with the same packet can differ here, and a shader for one is not one for the other.</summary>
    public GpuFieldKinds WorldFieldKinds { get; }
    /// <summary>What the packet reads and writes outside itself.</summary>
    public IrHead Head { get; }
    /// <summary>What its writes depend on.</summary>
    public IrHead HeadOfResults { get; }
    /// <summary>The packet form: constants in the pool, values in reused register words.</summary>
    public GpuEncodedKernel Encoded { get; }
    /// <summary>#395: the instructions after the passes, constants and lanes included, in the order of the packet.</summary>
    public IReadOnlyList<IrInstruction> Instructions { get; }
    /// <summary>
    /// #326: the operators of the project's shaders this kernel uses, by full name in ordinal order. Their keys in the packet are 1024, 1025, …
    /// whatever else the project has; an engine puts its own numbers in their place when it loads the package.
    /// </summary>
    public IReadOnlyList<string> ProjectOperators { get; } = [];
    /// <summary>The packs the packet names: the built-in one, then those of <see cref="ProjectOperators"/>.</summary>
    public IReadOnlyList<GpuPacketPack> Packs { get; } = GpuOperatorNames.Packs;
    /// <summary>#270: the F-Curve tables CurveLut instructions name by Aux (their words go to the constant pool).</summary>
    public IReadOnlyList<GpuCurveTable> CurveTables { get; }
    internal CompiledRegisterKernel(GpuIrKernel kernel, IReadOnlyList<ResourceDeclaration> resources, GpuParticleRecord record,
        IReadOnlyList<string>? worldFields = null, IReadOnlyList<string>? pointSets = null, uint systemSeed = 1, IReadOnlyList<string>? eventNames = null, GpuRememberedAttributes? remembered = null, IReadOnlyList<uint>? fieldKinds = null)
    {
        var (k, program, _) = kernel;
        SystemSeed = systemSeed;
        Record = record;
        KernelId = k.Id; Stage = k.Stage;
        AdvanceDefaultAge = k.Stage == KernelStage.Update && !program.Head.Has(IrUseKind.WritesAttribute, "Age");
        HoldsAge = k.HoldsAge;
        KernelKey = Guid.TryParse(k.Id, out var guid) ? guid : new Guid(SHA256.HashData(Encoding.UTF8.GetBytes(k.Id)).AsSpan(0, 16), bigEndian: true);
        if (GpuOperatorNames.AnyFromPacks && program.Instructions.Where(item => GpuOperatorNames.IsFromPack((GpuOp)item.Operation.Number)).ToArray() is { Length: > 0 } own)
        {
            ProjectOperators = [.. own.Select(item => GpuOperatorNames.FullName((GpuOp)item.Operation.Number)).Distinct().Order(StringComparer.Ordinal)];
            Packs = [.. Packs, .. ProjectOperators.GroupBy(name => name[..name.IndexOf('/')], name => name[(name.IndexOf('/') + 1)..]).Select(pack => ProjectNodePacks.PacketPack(pack.Key, pack))];
        }
        var encoding = new GpuEncoding(resources, worldFields ?? [], pointSets ?? [], eventNames ?? []);
        GpuIr.Bind(kernel, encoding, record.Named, remembered);
        // Lowered nodes (Collide Shape, F-Curve, Goal) repeat constants and parts of a calculation.
        IrPasses.ShareEqual(program);
        GpuIr.FoldContents(program); // after the equal ones: a number that is calculated here makes no two instructions equal that were not
        Instructions = program.Instructions;
        Head = program.Head;
        HeadOfResults = program.HeadOfResults();
        CurveTables = encoding.CurveTables.AsReadOnly();
        var projectKeys = ProjectOperators.Select((name, index) => (name, index)).ToDictionary(item => item.name, item => (uint)(GpuBuiltInPack.Numbers + item.index), StringComparer.Ordinal);
        Encoded = GpuEncodedKernel.Create(program, CurveTables, number => projectKeys.Count > 0 && GpuOperatorNames.IsFromPack((GpuOp)number)
            ? projectKeys[GpuOperatorNames.FullName((GpuOp)number)] : number, remembered?.Words ?? 0);
        WorldFieldKinds = Encoded.Program.Instructions.Where(item => item.Operation.Op == IrOp.WorldField)
            .Aggregate(GpuFieldKinds.None, (kinds, item) => kinds | (fieldKinds is not null && item.Aux < fieldKinds.Count ? (GpuFieldKinds)fieldKinds[(int)item.Aux] : GpuFieldKinds.All));
        IrListing.Listener?.Invoke(new("GPU", $"{k.Stage} {k.Id}", Encoded.Program, new GpuIrNames()));
        GpuVela.Listener?.Invoke(this);
        if (kernel.Before is { } before) GpuIr.Watch?.Compiled(new(k, before, Encoded.Program));
    }

    /// <summary>The one LGPK packet version (docs/design/format-versions.md).</summary>
    public const uint PacketVersion = 1;
    /// <summary>
    /// LE packet header (#225, docs/design/vm-typed-values.md): magic 'LGPK'@0, version1@4, instruction bytes 32@8,
    /// instruction count@12, register words@16, stage@20, instruction table hash@24 (#294, GpuOperatorNames.PacketHash), constant words@28,
    /// canonical big-endian GUID@32, default-age flag@48, layout word of the particle@52, flags@56 (1: records events, #175, when
    /// an Event Points set reads the system; 2: reads other particles by their ID, #562), system Seed@60 (#213). The encoded instructions follow at 64, then the
    /// constant pool padded to 16 bytes; int/bool constants never pass through float conversion.
    /// Host lifecycle initialization/age/death rules must match the exported compute entry points.
    /// </summary>
    public byte[] SerializeLittleEndian(bool recordsEvents = false)
    {
        var encoded = Encoded;
        if (encoded.Instructions.Count > 65536 + 1024 || encoded.Constants.Count > 65536)
            throw new InvalidOperationException("Register packet limit exceeded.");
        var constantBytes = (encoded.Constants.Count + 3) / 4 * 16;
        var bytes = new byte[checked(HeaderBytes + encoded.Instructions.Count * InstructionStride + constantBytes)];
        var s = bytes.AsSpan();
        s[0] = (byte)'L'; s[1] = (byte)'G'; s[2] = (byte)'P'; s[3] = (byte)'K';
        void UInt(int offset, uint value) => BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(offset, 4), value);
        UInt(4, PacketVersion); UInt(8, InstructionStride); UInt(12, (uint)encoded.Instructions.Count); UInt(16, encoded.RegisterWords);
        UInt(20, (uint)Stage); UInt(24, ProjectOperators.Count == 0 ? GpuOperatorNames.BuiltInPacketHash : GpuOperatorNames.PacketHash(Packs)); UInt(28, (uint)encoded.Constants.Count);
        KernelKey.TryWriteBytes(s.Slice(32, 16), bigEndian: true, out _);
        UInt(48, HoldsAge ? 2u : AdvanceDefaultAge ? 1u : 0u);
        UInt(52, ParticleLayout);
        UInt(56, (recordsEvents ? 1u : 0u) | (Remembers ? 2u : 0u));
        UInt(60, SystemSeed);
        for (int i = 0; i < encoded.Instructions.Count; i++)
            for (int k = 0; k < GpuEncodedKernel.InstructionWords; k++)
                UInt(HeaderBytes + i * InstructionStride + k * 4, encoded.Instructions[i][k]);
        var pool = HeaderBytes + encoded.Instructions.Count * InstructionStride;
        for (int k = 0; k < encoded.Constants.Count; k++) UInt(pool + k * 4, encoded.Constants[k]);
        return bytes;
    }
}
