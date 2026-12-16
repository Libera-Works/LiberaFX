using System.Buffers.Binary;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

namespace LiberaGpu.Core;

public enum GpuInstructionOpcode : uint
{
    Constant = 0, ReadAttribute = 1, ReadUniform = 2, Add = 3, Sub = 4, Mul = 5, Div = 6,
    Sin = 7, Cos = 8, Clamp = 9, Min = 10, Max = 11, Normalize = 12, Length = 13,
    Compose = 14, Select = 15, Random = 16, Component = 17, WriteAttribute = 18,
    Abs = 19, Floor = 20, Ceil = 21, Round = 22, Frac = 23, Mod = 24, Sign = 25,
    Pow = 26, Sqrt = 27, Exp = 28, Log = 29, Lerp = 30, Smoothstep = 31, Remap = 32,
    Dot = 33, Cross = 34, Distance = 35, Saturate = 36,
    GradientNoise3D = 37, Fbm = 38, Turbulence = 39, CurlNoise = 40, SampleFlowMap = 41,
    GreaterThan = 42, LessThan = 43, Ease = 48,
    // Aux = field texture slot; Integer0 = channel | outOfBounds << 4 | nearest << 8; immediate = default value.
    SampleField = 52, FieldInside = 53,
    // Aux = index in the effect's Field table; Integer0 = output selector (0 influence … 19 capture order, 20 velocity).
    WorldField = 54,
    // Aux = the SceneDepth slot; Integer0 = output selector; Float0 = thickness (W7c).
    SceneDepth = 55, SceneCollide = 56,
    // Aux = index in the scope's Point Set table (Sample, Count); Integer0 = domain or attribute; Float0 = random stream.
    PointSetSample = 57, PointSetRead = 58, PointSetCount = 59,
    // #182: a, b, c, d = the four Float4 rows of a matrix; Aux = output (0 position, 1 rotation degrees, 2 scale,
    // 3 valid, 4 quaternion), in the CPU Decompose Transform's port order.
    DecomposeTransform = 66,
    // #175: a = Float condition; records the particle into the Events buffer (header word 14).
    EmitEvent = 69,
    // #144 Fast math, per float lane (b broadcast for FAtan2 and FPow, as Pow).
    FSin = 70, FCos = 71, FTan = 72, FExp = 73, FLog = 74, FAtan2 = 75, FPow = 76
}
public enum GpuAttributeSlot : uint { Position = 0, Velocity = 1, Color = 2, Size = 3, Rotation = 4, Age = 5, Lifetime = 6, Alive = 7, Seed = 8, Custom0 = 9, Custom1 = 10, Custom2 = 11 }
public enum GpuUniformSlot : uint
{
    DeltaTime = 0, Time = 1, EmitterPosition = 2,
    EmitterRow0 = 3, EmitterRow1 = 4, EmitterRow2 = 5, EmitterRow3 = 6,
    EmitterDeltaRow0 = 7, EmitterDeltaRow1 = 8, EmitterDeltaRow2 = 9, EmitterDeltaRow3 = 10,
    EmitterDeltaPosition = 11, ParticleIndex = 12,
    // #212, Spawn and Update only: Spawn Index (the place among this step's spawns, -1 in Update).
    SpawnIndex = 13,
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
    // #249, render stage only (GpuRenderGraph and GpuTopologyRender): the draw's LOD Fade (fade, progress, direction, 0).
    LodFade = 25,
    // Custom Topology only: host inputs 0..31 of the rule graph (TopologyInput0 + k).
    TopologyInput0 = 32
}

/// <summary>
/// 64-byte, 16-byte-slot GPU instruction contract. uint fields at 0/4/8/12/16/20/24/28 are
/// opcode/destination/a/b/c/type/aux/d. Float immediate is at 32; exact integer/bool uint4 at 48.
/// Unused registers are uint.MaxValue. Aux is attribute/uniform slot or component index.
/// The interpreter must implement the same typed scalar-broadcast and safe math policies as exported shaders.
/// </summary>
[StructLayout(LayoutKind.Explicit, Size = 64)]
public readonly struct GpuInstruction
{
    [FieldOffset(0)] public readonly GpuInstructionOpcode Opcode;
    [FieldOffset(4)] public readonly uint Destination;
    [FieldOffset(8)] public readonly uint A;
    [FieldOffset(12)] public readonly uint B;
    [FieldOffset(16)] public readonly uint C;
    [FieldOffset(20)] public readonly GpuType Type;
    [FieldOffset(24)] public readonly uint Aux;
    [FieldOffset(28)] public readonly uint D;
    [FieldOffset(32)] public readonly Vector4 FloatImmediate;
    [FieldOffset(48)] public readonly uint Integer0;
    [FieldOffset(52)] public readonly uint Integer1;
    [FieldOffset(56)] public readonly uint Integer2;
    [FieldOffset(60)] public readonly uint Integer3;
    internal GpuInstruction(GpuInstructionOpcode opcode, uint dst, uint a, uint b, uint c, uint d, GpuType type, uint aux, Vector4 immediate, uint integer0 = 0)
    {
        Opcode = opcode; Destination = dst; A = a; B = b; C = c; D = d; Type = type; Aux = aux;
        FloatImmediate = immediate; Integer0 = integer0; Integer1 = 0; Integer2 = 0; Integer3 = 0;
    }
}
public sealed record InstructionMapping(int Instruction, string NodeId, string? PinId, TextSpan? Span);
public sealed class CompiledRegisterKernel
{
    /// <summary>#225: the bytes of one encoded instruction in the packet (GpuEncodedKernel).</summary>
    public const int InstructionStride = 32;
    public const int HeaderBytes = 64;
    public const uint MissingRegister = uint.MaxValue;
    public string KernelId { get; }
    public Guid KernelKey { get; }
    public KernelStage Stage { get; }
    public bool AdvanceDefaultAge { get; }
    public uint CustomFloatStride { get; }
    /// <summary>#213: the program's system Seed, header word 15 (the Spawn kernel makes particle Seeds from it).</summary>
    public uint SystemSeed { get; }
    /// <summary>SSA values of <see cref="Instructions"/> (the compiler's form; the packet stores words).</summary>
    public uint RegisterCount { get; }
    /// <summary>#225: register words per particle in the packet (header word 4), at most GpuEncodedKernel.MaxRegisterWords.</summary>
    public uint RegisterWords => Encoded.RegisterWords;
    /// <summary>The packet form: constants in the pool, values in reused register words.</summary>
    public GpuEncodedKernel Encoded { get; }
    /// <summary>The compiler's SSA form: instruction i writes register i (constants included), then the stores.</summary>
    public IReadOnlyList<GpuInstruction> Instructions { get; }
    public IReadOnlyList<InstructionMapping> Mappings { get; }
    internal CompiledRegisterKernel(KernelGraph k, IReadOnlyList<ResourceDeclaration> resources, IReadOnlyList<AttributeDeclaration> attributes,
        IReadOnlyList<string>? worldFields = null, IReadOnlyList<string>? pointSets = null, uint systemSeed = 1)
    {
        SystemSeed = systemSeed;
        worldFields ??= [];
        pointSets ??= [];
        k = GpuCompiler.MaterializeUnconnectedDefaults(k);
        var customLayout = ParticleAbi.ComputeExtendedLayout(attributes);
        CustomFloatStride = (uint)customLayout.FloatStride;
        KernelId = k.Id; Stage = k.Stage;
        AdvanceDefaultAge = k.Stage == KernelStage.Update && !k.Writes.Any(w => w.Attribute == "Age");
        KernelKey = Guid.TryParse(k.Id, out var guid) ? guid : new Guid(SHA256.HashData(Encoding.UTF8.GetBytes(k.Id)).AsSpan(0, 16), bigEndian: true);
        var lookup = k.Nodes.ToDictionary(n => n.Id, StringComparer.Ordinal);
        var ordered = GpuCompiler.Topological(lookup);
        var nextReg = (uint)ordered.Count;
        var registers = ordered.Select((n, i) => (n.Id, Register: (uint)i)).ToDictionary(x => x.Id, x => x.Register, StringComparer.Ordinal);
        var resourceIndices = resources.Select((resource, index) => (resource.Id, Index: (uint)index))
            .ToDictionary(x => x.Id, x => x.Index, StringComparer.Ordinal);
        var instructions = new List<GpuInstruction>();
        var mappings = new List<InstructionMapping>();
        foreach (var n in ordered)
        {
            if (n.Op == GpuOp.Reroute)
            {
                registers[n.Id] = registers[n.Inputs[0]];
                continue;
            }
            uint Ref(int i) => i < n.Inputs.Count ? registers[n.Inputs[i]] : MissingRegister;
            if (n.Op == GpuOp.FCurve)
            {
                var (minT, maxT, samples) = (n.Curve ?? GpuCurveData.DefaultLinear()).SampleTable(17);
                uint EmitOp(GpuInstructionOpcode op, uint a, uint b = MissingRegister, uint c = MissingRegister,
                    GpuType t = GpuType.Float, float f0 = 0f, uint? dst = null)
                {
                    var r = dst ?? nextReg++;
                    mappings.Add(new(instructions.Count, n.Id, "out", n.SourceSpan));
                    instructions.Add(new(op, r, a, b, c, MissingRegister, t, 0, new(f0, 0, 0, 0), 0));
                    return r;
                }
                var minTReg = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: minT);
                var invSpanReg = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: 16.0f / (maxT - minT));
                var zeroReg = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: 0f);
                var oneReg = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: 1f);
                var sixteenReg = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: 16f);
                var diff = EmitOp(GpuInstructionOpcode.Sub, Ref(0), minTReg);
                var rawScaled = EmitOp(GpuInstructionOpcode.Mul, diff, invSpanReg);
                var scaled = EmitOp(GpuInstructionOpcode.Clamp, rawScaled, zeroReg, sixteenReg);
                var acc = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: samples[16]);
                for (var seg = 15; seg >= 0; seg--)
                {
                    var segEdge = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: seg + 1f);
                    var cond = EmitOp(GpuInstructionOpcode.LessThan, scaled, segEdge, t: GpuType.Bool);
                    var segStart = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: seg);
                    var localT = EmitOp(GpuInstructionOpcode.Sub, scaled, segStart);
                    var clampedT = EmitOp(GpuInstructionOpcode.Clamp, localT, zeroReg, oneReg);
                    var v0 = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: samples[seg]);
                    var v1 = EmitOp(GpuInstructionOpcode.Constant, MissingRegister, f0: samples[seg + 1]);
                    var segVal = EmitOp(GpuInstructionOpcode.Lerp, v0, v1, clampedT);
                    acc = EmitOp(GpuInstructionOpcode.Select, cond, segVal, acc, dst: seg == 0 ? registers[n.Id] : null);
                }
                continue;
            }
            uint AttributeSlot(string name) =>
                Enum.TryParse<GpuAttributeSlot>(name, out var slot)
                    ? (uint)slot
                    : 12u + (uint)customLayout.Offsets[name].FloatOffset;
            uint aux = n.Op switch
            {
                GpuOp.ReadAttribute => AttributeSlot(n.Attribute!),
                GpuOp.ReadUniform => n.Uniform switch { "deltaTime" => (uint)GpuUniformSlot.DeltaTime, "time" => (uint)GpuUniformSlot.Time, "emitterPosition" => (uint)GpuUniformSlot.EmitterPosition,
                    "emitterRow0" => 3, "emitterRow1" => 4, "emitterRow2" => 5, "emitterRow3" => 6,
                    "emitterDeltaRow0" => 7, "emitterDeltaRow1" => 8, "emitterDeltaRow2" => 9, "emitterDeltaRow3" => 10,
                    "emitterDeltaPosition" => 11, "particleId" => 12,
                    // #212 Spawn Index (Spawn/Update; slot 13 is ViewRow0 only in render kernels).
                    "spawnIndex" when k.Stage != KernelStage.Render => (uint)GpuUniformSlot.SpawnIndex,
                    // #109: Spawn/Update read it from the gpu-particle constants, render kernels from the render-graph constants.
                    "qualityTier" => (uint)GpuUniformSlot.QualityTier,
                    "viewRow0" or "viewRow1" or "viewRow2" or "viewRow3" when k.Stage == KernelStage.Render => 13u + (uint)(n.Uniform[^1] - '0'),
                    "drawRow0" or "drawRow1" or "drawRow2" or "drawRow3" when k.Stage == KernelStage.Render => 17u + (uint)(n.Uniform[^1] - '0'),
                    "sizeScale" when k.Stage == KernelStage.Render => 21u,
                    "viewProjection" when k.Stage == KernelStage.Render => (uint)GpuUniformSlot.ViewProjection,
                    GpuRenderKernel.RibbonTangentUniform when k.Stage == KernelStage.Render => (uint)GpuUniformSlot.RibbonTangent,
                    "lodFade" when k.Stage == KernelStage.Render => (uint)GpuUniformSlot.LodFade, // #249
                    "discontinuity" when k.Stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityHappened,
                    "discontinuityKind" when k.Stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityKind,
                    "discontinuityDistance" when k.Stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityDistance,
                    "discontinuityOffset" when k.Stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityOffset,
                    "discontinuityDeltaRow0" or "discontinuityDeltaRow1" or "discontinuityDeltaRow2" or "discontinuityDeltaRow3"
                        when k.Stage != KernelStage.Render => (uint)GpuUniformSlot.DiscontinuityDeltaRow0 + (uint)(n.Uniform[^1] - '0'),
                    // Custom Topology inputs (index, count, nearest point, ...), computed per point by the topology kernel.
                    _ when k.Stage == KernelStage.Render && GpuRenderKernel.TopologyInput(n.Uniform) is { } topologyInput => 32u + topologyInput,
                    _ => throw new InvalidOperationException() },
                GpuOp.Component or GpuOp.DecomposeTransform => (uint)n.ComponentIndex!.Value,
                GpuOp.SampleFlowMap or GpuOp.SampleField or GpuOp.FieldInside => resourceIndices[n.Resource!],
                GpuOp.WorldField => (uint)GpuWorldFields.Index(worldFields, n.Resource!),
                GpuOp.SceneDepth or GpuOp.SceneCollide => resourceIndices[GpuSceneDepth.SlotId],
                GpuOp.PointSetSample or GpuOp.PointSetCount => (uint)GpuPointSets.Index(pointSets, n.Resource!),
                _ => 0
            };
            var floats = new float[4]; uint integer = 0;
            uint d = Ref(3);
            if (n.Op == GpuOp.Constant)
            {
                if (GpuOperationRegistry.Float(n.Type))
                    for (int i = 0; i < n.Value.Count; i++) floats[i] = (float)n.Value[i];
                else integer = n.Type == GpuType.Int ? unchecked((uint)(int)n.Value[0]) : (uint)n.Value[0];
            }
            else if (n.Op == GpuOp.SampleFlowMap && n.Type == GpuType.Float3)
            {
                var settings = resources[(int)aux].FlowMap!;
                floats[0] = (float)settings.WorldMinimumU;
                floats[1] = (float)settings.WorldMinimumV;
                floats[2] = (float)(settings.WorldMaximumU - settings.WorldMinimumU);
                floats[3] = (float)(settings.WorldMaximumV - settings.WorldMinimumV);
                d = (uint)settings.AxisU | (uint)settings.AxisV << 2;
            }
            if (n.Op == GpuOp.SampleFlowMap)
                integer = (uint)resources[(int)aux].FlowMap!.Encoding;
            if (n.Op == GpuOp.WorldField) integer = (uint)n.ComponentIndex!.Value;
            // An unbound user attribute (#107) gets a column no set has, so it reads zeros.
            if (GpuPointSets.IsPointSetOp(n.Op)) integer = n.ComponentIndex is { } component ? (uint)component : 0xffffu;
            // #101: the built-in Bone Indices / Bone Weights reads are runtime columns 24 / 25 (after the user columns).
            if (n.Op == GpuOp.PointSetRead && n.Resource is null && n.ComponentIndex is { } bone && GpuPointSets.IsBoneAttribute(bone))
                integer = (uint)GpuPointSets.RuntimeColumn(bone);
            if (n.Op == GpuOp.PointSetSample) floats[0] = n.Value.Count > 0 ? (float)n.Value[0] : 0f;
            if (n.Op is GpuOp.SceneDepth or GpuOp.SceneCollide)
            {
                integer = (uint)n.ComponentIndex!.Value;
                floats[0] = (float)(n.Value.Count == 1 ? n.Value[0] : GpuSceneDepth.DefaultThickness);
            }
            if (n.Op is GpuOp.SampleField or GpuOp.FieldInside)
            {
                var field = resources[(int)aux].Field!;
                integer = FieldEncoding(field);
                var fallback = field.DefaultValue ?? [];
                for (int i = 0; i < fallback.Length && i < 4; i++) floats[i] = (float)fallback[i];
            }
            mappings.Add(new(instructions.Count, n.Id, "out", n.SourceSpan));
            instructions.Add(new((GpuInstructionOpcode)(uint)n.Op, registers[n.Id], Ref(0), Ref(1), Ref(2), d, n.Type, aux, new(floats[0], floats[1], floats[2], floats[3]), integer));
        }
        foreach (var w in k.Writes)
        {
            mappings.Add(new(instructions.Count, w.Id, "value", w.SourceSpan));
            // Render kernels never write particles: "output:N" is the float offset in the per-particle render output row.
            var slot = k.Stage == KernelStage.Render ? GpuRenderKernel.OutputOffset(w.Attribute)
                : Enum.TryParse<GpuAttributeSlot>(w.Attribute, out var builtinSlot)
                ? (uint)builtinSlot
                : 12u + (uint)customLayout.Offsets[w.Attribute].FloatOffset;
            instructions.Add(new(GpuInstructionOpcode.WriteAttribute, MissingRegister, registers[w.Value], MissingRegister, MissingRegister, MissingRegister,
                lookup[w.Value].Type, slot, Vector4.Zero));
        }
        var (compact, compactMappings, registerCount) = Compact(instructions, mappings);
        RegisterCount = registerCount;
        Instructions = Array.AsReadOnly(compact); Mappings = Array.AsReadOnly(compactMappings);
        Encoded = new GpuEncodedKernel(Instructions);
    }

    /// <summary>
    /// Shares identical instructions and numbers the registers the way the packet requires: instruction i writes
    /// register i, then the stores. Every opcode is a pure function of its operands, immediates and the particle's
    /// state at the start of the kernel (the stores come last), so an instruction equal to an earlier one in all
    /// but its destination reads the earlier register instead. Lowered nodes (Collide Shape, F-Curve, Goal) repeat
    /// constants and sub-expressions; without sharing a kernel can pass the runtime's 128-register limit
    /// (kLbGpuMaxRegisters). The numbering also drops the slots Reroute nodes held without an instruction.
    /// </summary>
    private static (GpuInstruction[] Instructions, InstructionMapping[] Mappings, uint Registers) Compact(
        IReadOnlyList<GpuInstruction> instructions, IReadOnlyList<InstructionMapping> mappings)
    {
        var renamed = new Dictionary<uint, uint>();
        // Keyed on the exact bits: -0 and 0 (or two NaNs) are different constants.
        var shared = new Dictionary<(GpuInstructionOpcode, uint, uint, uint, uint, GpuType, uint, uint, uint, uint, uint, uint), uint>();
        var kept = new List<GpuInstruction>(instructions.Count);
        var keptMappings = new List<InstructionMapping>(instructions.Count);
        var registers = 0u;
        uint Rename(uint register) => register == MissingRegister ? register
            : renamed.TryGetValue(register, out var index) ? index
            : throw new InvalidOperationException("A GPU instruction reads a register before it is written.");
        for (var i = 0; i < instructions.Count; i++)
        {
            var source = instructions[i];
            // Sample Flow Map with a Float3 result keeps its axis selection in D, not a register.
            var dIsImmediate = source.Opcode == (GpuInstructionOpcode)(uint)GpuOp.SampleFlowMap && source.Type == GpuType.Float3;
            var operands = new GpuInstruction(source.Opcode, 0, Rename(source.A), Rename(source.B), Rename(source.C),
                dIsImmediate ? source.D : Rename(source.D), source.Type, source.Aux, source.FloatImmediate, source.Integer0);
            if (source.Destination == MissingRegister)
            {
                keptMappings.Add(mappings[i] with { Instruction = kept.Count });
                kept.Add(new(operands.Opcode, MissingRegister, operands.A, operands.B, operands.C, operands.D,
                    operands.Type, operands.Aux, operands.FloatImmediate, operands.Integer0));
                continue;
            }
            var key = (operands.Opcode, operands.A, operands.B, operands.C, operands.D, operands.Type, operands.Aux,
                BitConverter.SingleToUInt32Bits(operands.FloatImmediate.X), BitConverter.SingleToUInt32Bits(operands.FloatImmediate.Y),
                BitConverter.SingleToUInt32Bits(operands.FloatImmediate.Z), BitConverter.SingleToUInt32Bits(operands.FloatImmediate.W),
                operands.Integer0);
            if (shared.TryGetValue(key, out var existing))
            {
                renamed[source.Destination] = existing;
                continue;
            }
            var register = (uint)kept.Count;
            renamed[source.Destination] = register;
            shared[key] = register;
            keptMappings.Add(mappings[i] with { Instruction = kept.Count });
            kept.Add(new(operands.Opcode, register, operands.A, operands.B, operands.C, operands.D,
                operands.Type, operands.Aux, operands.FloatImmediate, operands.Integer0));
            registers++;
        }
        return (kept.ToArray(), keptMappings.ToArray(), registers);
    }

    internal static uint FieldEncoding(Fields.FieldDescriptor field) =>
        (uint)GpuFieldSlots.Channel(field) | (uint)field.OutOfBounds << 4 | (field.Sampling == Fields.FieldSampling.Nearest ? 1u : 0u) << 8 |
        (GpuFieldSlots.Volume(field) ? 1u : 0u) << 9;

    /// <summary>The one LGPK packet version (docs/design/format-versions.md).</summary>
    public const uint PacketVersion = 1;
    /// <summary>
    /// LE packet header (#225, docs/design/vm-typed-values.md): magic 'LGPK'@0, version1@4, instruction bytes 32@8,
    /// instruction count@12, register words@16, stage@20, particle stride80@24, constant words@28,
    /// canonical big-endian GUID@32, default-age flag@48, custom float stride@52, records-events flag@56 (#175: 1 when
    /// an Event Points set reads the system), system Seed@60 (#213). The encoded instructions follow at 64, then the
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
        UInt(20, (uint)Stage); UInt(24, 80); UInt(28, (uint)encoded.Constants.Count);
        KernelKey.TryWriteBytes(s.Slice(32, 16), bigEndian: true, out _);
        UInt(48, AdvanceDefaultAge ? 1u : 0u);
        UInt(52, CustomFloatStride);
        UInt(56, recordsEvents ? 1u : 0u);
        UInt(60, SystemSeed);
        for (int i = 0; i < encoded.Instructions.Count; i++)
            for (int k = 0; k < GpuEncodedKernel.InstructionWords; k++)
                UInt(HeaderBytes + i * InstructionStride + k * 4, encoded.Instructions[i][k]);
        var pool = HeaderBytes + encoded.Instructions.Count * InstructionStride;
        for (int k = 0; k < encoded.Constants.Count; k++) UInt(pool + k * 4, encoded.Constants[k]);
        return bytes;
    }
}
