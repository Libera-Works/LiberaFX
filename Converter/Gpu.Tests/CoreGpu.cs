using System.Numerics;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using LiberaFx.Converter.Gpu;

/// <summary>
/// #291: the values these tests expect, from the native Core over the C ABI (liberafx/Math.h). The GPU
/// interpreter's operations come from its own shader source compiled into liberafx_native (libera_gpu_pure_operation);
/// the random rule and the VM operations from Core. C# keeps no copy of the maths (docs/design/shared-contracts.md).
/// The library is the one LiberaFxNative.targets copies beside the tests, or LIBERAFX_NATIVE_TEST_LIBRARY /
/// LIBERAFX_PREVIEW_NATIVE_LIBRARY.
/// </summary>
internal static class CoreGpu
{
    // Value types of an operand reference (bits 24-27) and of an instruction (GpuInterpreterCore.lsl).
    public const uint FloatType = 0, IntType = 1, UintType = 2, Float2Type = 4, Float3Type = 5, Float4Type = 6;

    private static IntPtr _library;

    [ModuleInitializer]
    internal static void Register() => NativeLibrary.SetDllImportResolver(typeof(CoreGpu).Assembly, Resolve);

    private static IntPtr Resolve(string name, Assembly assembly, DllImportSearchPath? path)
    {
        if (name != "liberafx_native") return IntPtr.Zero;
        foreach (var variable in new[] { "LIBERAFX_NATIVE_TEST_LIBRARY", "LIBERAFX_PREVIEW_NATIVE_LIBRARY" })
            if (Environment.GetEnvironmentVariable(variable) is { Length: > 0 } file)
                return Load(file);   // no other one is taken for it
        return Load(Path.Combine(AppContext.BaseDirectory, OperatingSystem.IsWindows() ? "liberafx_native.dll"
            : OperatingSystem.IsMacOS() ? "libliberafx_native.dylib" : "libliberafx_native.so"));
    }

    /// <summary>Says which library it is, so that a stale one is seen (#430; Tools/liberatools/suite_run.py says which one it built).</summary>
    private static IntPtr Load(string file)
    {
        if (_library != IntPtr.Zero) return _library;   // the runtime asks once for each function
        _library = NativeLibrary.Load(file);
        Console.WriteLine($"liberafx_native loaded: {file}, SHA-256 {Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(file)))[..12]}");
        return _library;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct VmOperationInfo
    {
        public IntPtr Id, Operation;
        public byte InputCount, OutputCount, InputWords, ResultWords;
        public uint InputTypes, OutputTypes, OutputOffsets;
        public byte Batch, Reserved0, Reserved1, Reserved2;
    }

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_gpu_pure_operation(uint[] instruction, uint[] operands, uint[]? constants, uint constantWords,
        [Out] uint[] result);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern uint libera_random_word(uint seed, uint sampleIndex, uint stream);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern double libera_random_unit(uint seed, uint sampleIndex, uint stream);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern uint libera_random_instance_system_seed(uint systemSeed, uint instanceSeed);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern uint libera_random_particle_seed(uint systemSeed, ulong id);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern uint libera_vm_operation_count();

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_vm_operation_info(ushort op, out VmOperationInfo info);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_vm_evaluate(ushort op, float[] inputs, uint inputWords, [Out] float[] result, uint resultWords,
        uint lanes, out uint failedLane);

    /// <summary>One GPU interpreter operation: the result's four words. Operands are (value type, words).</summary>
    public static uint[] Pure(uint opcode, uint type, uint aux, params (uint Type, uint[] Words)[] operands)
    {
        var instruction = new uint[8];
        instruction[0] = opcode | type << 16;
        var words = new uint[16];
        for (var index = 0; index < 4; index++)
        {
            var (operandType, values) = index < operands.Length ? operands[index] : (0u, []);
            instruction[2 + index] = index < operands.Length ? operandType << 24 | (uint)(index * 4) : 0xffffffffu;
            for (var lane = 0; lane < Math.Min(4, values.Length); lane++) words[index * 4 + lane] = values[lane];
        }
        instruction[6] = aux;
        var result = new uint[4];
        var status = libera_gpu_pure_operation(instruction, words, null, 0, result);
        if (status != 0) throw new InvalidOperationException($"libera_gpu_pure_operation({opcode}) gave {status}.");
        return result;
    }

    public static (uint, uint[]) F(params float[] lanes) => (lanes.Length switch { 1 => FloatType, 2 => Float2Type, 3 => Float3Type, _ => Float4Type },
        [.. lanes.Select(BitConverter.SingleToUInt32Bits)]);
    private static (uint, uint[]) F(Vector3 v) => F(v.X, v.Y, v.Z);
    private static (uint, uint[]) F(Vector4 v) => F(v.X, v.Y, v.Z, v.W);
    private static float Float(uint word) => BitConverter.UInt32BitsToSingle(word);

    /// <summary>A float operation on scalars (opcodes of GpuOp where a node is one instruction).</summary>
    public static float Scalar(GpuOp op, float a, float b = 0, float c = 0) => Float(Pure((uint)op, FloatType, 0, F(a), F(b), F(c))[0]);
    public static int Scalar(GpuOp op, int a, int b = 0) =>
        (int)Pure((uint)op, IntType, 0, (IntType, [(uint)a]), (IntType, [(uint)b]))[0];
    public static uint Scalar(GpuOp op, uint a, uint b = 0) => Pure((uint)op, UintType, 0, (UintType, [a]), (UintType, [b]))[0];

    public static float Remap(float a, Vector2 sourceRange, Vector2 targetRange) =>
        Float(Pure((uint)GpuOp.Remap, FloatType, 0, F(a), F(sourceRange.X, sourceRange.Y), F(targetRange.X, targetRange.Y))[0]);
    public static float Dot(Vector3 a, Vector3 b) => Float(Pure((uint)GpuOp.Dot, FloatType, 0, F(a), F(b))[0]);
    public static float Dot(Vector4 a, Vector4 b) => Float(Pure((uint)GpuOp.Dot, FloatType, 0, F(a), F(b))[0]);
    public static float Distance(Vector3 a, Vector3 b) => Float(Pure((uint)GpuOp.Distance, FloatType, 0, F(a), F(b))[0]);
    public static Vector3 Cross(Vector3 a, Vector3 b)
    {
        var r = Pure((uint)GpuOp.Cross, Float3Type, 0, F(a), F(b));
        return new(Float(r[0]), Float(r[1]), Float(r[2]));
    }

    /// <summary>Gradient (octaves and gain unused), Fbm and Turbulence at a point (defaults as the DSL's).</summary>
    public static float Noise(GpuOp op, Vector3 p, uint seed = 0, int octaves = 4, float gain = 0.5f) =>
        Float(Pure((uint)op, FloatType, 0, F(p), (UintType, [seed]), (IntType, [(uint)octaves]), F(gain))[0]);

    public static Vector3 CurlNoise(Vector3 p, uint seed = 0, int octaves = 4, float gain = 0.5f)
    {
        var r = Pure((uint)GpuOp.CurlNoise, Float3Type, 0, F(p), (UintType, [seed]), (IntType, [(uint)octaves]), F(gain));
        return new(Float(r[0]), Float(r[1]), Float(r[2]));
    }

    /// <summary>Decompose Transform (opcode 66): selector 0 position, 1 rotation degrees, 2 scale, 3 valid, 4 quaternion.</summary>
    public static Vector4 Decompose(Vector4 row0, Vector4 row1, Vector4 row2, Vector4 row3, uint selector)
    {
        var r = Pure((uint)GpuInstructionOpcode.DecomposeTransform, Float4Type, selector, F(row0), F(row1), F(row2), F(row3));
        return new(Float(r[0]), Float(r[1]), Float(r[2]), Float(r[3]));
    }

    public static uint RandomWord(uint seed, uint sampleIndex, uint stream = 0) => libera_random_word(seed, sampleIndex, stream);
    public static float RandomUnit(uint seed, uint sampleIndex, uint stream = 0) => (float)libera_random_unit(seed, sampleIndex, stream);
    public static uint InstanceSystemSeed(uint systemSeed, uint instanceSeed) => libera_random_instance_system_seed(systemSeed, instanceSeed);
    public static uint ParticleSeed(uint systemSeed, ulong id) => libera_random_particle_seed(systemSeed, id);

    /// <summary>One VM table operation by its id ("ComposeTransform"), for one lane.</summary>
    public static float[] Vm(string id, params float[] inputs)
    {
        for (var op = 1u; op < libera_vm_operation_count(); op++)
        {
            if (libera_vm_operation_info((ushort)op, out var info) != 0 || Marshal.PtrToStringAnsi(info.Id) != id) continue;
            var result = new float[info.ResultWords];
            if (libera_vm_evaluate((ushort)op, inputs, (uint)inputs.Length, result, info.ResultWords, 1, out _) != 0)
                throw new InvalidOperationException($"libera_vm_evaluate({id}) failed.");
            return result;
        }
        throw new InvalidOperationException($"No VM operation {id}.");
    }

    /// <summary>Rows 0..2 of Compose Transform in TRS order: the rotation (roll, pitch, yaw degrees) times the column
    /// scale, then the position.</summary>
    public static (Vector4 Row0, Vector4 Row1, Vector4 Row2) ComposeTrs(Vector3 position, Vector3 degrees, Vector3 scale)
    {
        var m = Vm("ComposeTransform", position.X, position.Y, position.Z, degrees.X, degrees.Y, degrees.Z, scale.X, scale.Y,
            scale.Z, BitConverter.Int32BitsToSingle(0));
        return (new(m[0], m[1], m[2], m[3]), new(m[4], m[5], m[6], m[7]), new(m[8], m[9], m[10], m[11]));
    }
}
