using System.Numerics;
using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;

/// <summary>
/// #291: the values these tests expect, computed by Core over the C ABI (LbInteropMath.h): the shared random rule, the
/// built-in nodes and the VM table operations. C# keeps no copy of them (runtime.md, "C# never re-implements a value
/// computation").
/// </summary>
internal static class CoreValues
{
    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern uint libera_random_word(uint seed, uint sampleIndex, uint stream);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern double libera_random_unit(uint seed, uint sampleIndex, uint stream);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern uint libera_random_instance_system_seed(uint systemSeed, uint instanceSeed);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern uint libera_random_particle_seed(uint systemSeed, ulong id);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_builtin_node_evaluate(byte[] typeId, float[] inputs, uint inputWords, [Out] float[] outputs,
        uint outputWords);

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_vm_evaluate(ushort op, float[] inputs, uint inputWords, [Out] float[] result, uint resultWords,
        uint lanes, out uint failedLane);

    public static uint RandomWord(uint seed, uint sampleIndex, uint stream = 0) => libera_random_word(seed, sampleIndex, stream);

    /// <summary>The shared rule's unit value (24 bits, so exact as a float).</summary>
    public static float RandomUnit(uint seed, uint sampleIndex, uint stream = 0) => (float)libera_random_unit(seed, sampleIndex, stream);

    public static uint InstanceSystemSeed(uint systemSeed, uint instanceSeed) => libera_random_instance_system_seed(systemSeed, instanceSeed);

    public static uint ParticleSeed(uint systemSeed, ulong id) => libera_random_particle_seed(systemSeed, id);

    // Built-in node type ids, in UUID text byte order (Core/Source/Vm/LbBuiltin*Nodes.cpp, Core/Source/Math/LbNoiseNodes.cpp).
    private static byte[] MathNode(byte id) => [0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44, 0, 0, 0, 0, 0, id];
    private static byte[] NoiseNode(byte id) => [0x5e, 0x1d, 0x01, 0x66, 0x7a, 0x1d, 0x4e, 0x2b, 0x9c, 0x3f, 0, 0, 0, 0, 0, id];

    /// <summary>A stateless built-in node called once, as the VM calls it.</summary>
    public static float[] Node(byte[] typeId, int outputWords, params float[] inputs)
    {
        var outputs = new float[outputWords];
        var result = libera_builtin_node_evaluate(typeId, inputs, (uint)inputs.Length, outputs, (uint)outputWords);
        if (result != 0) throw new InvalidOperationException($"libera_builtin_node_evaluate gave {result}.");
        return outputs;
    }

    public static float Lerp(float a, float b, float amount) => Node(MathNode(21), 1, a, b, amount)[0];
    public static float Saturate(float value) => Node(MathNode(55), 1, value)[0];
    public static float Ease(float value, float type) => Node(MathNode(58), 1, value, type)[0];

    public static Vector3 CurlNoise(Vector3 position, uint seed, int octaves, float gain)
    {
        var value = Node(NoiseNode(4), 3, position.X, position.Y, position.Z, seed, octaves, gain);
        return new(value[0], value[1], value[2]);
    }

    /// <summary>One VM table operation for one lane (inputs in order, Int32 as its bits).</summary>
    public static float[] Vm(VmOp op, int resultWords, params float[] inputs)
    {
        var result = new float[resultWords];
        var status = libera_vm_evaluate((ushort)op, inputs, (uint)inputs.Length, result, (uint)resultWords, 1, out _);
        if (status != 0) throw new InvalidOperationException($"libera_vm_evaluate({op}) gave {status}.");
        return result;
    }

    /// <summary>Rows 0..2 of Compose Transform (TRS order): rotation (roll, pitch, yaw degrees) by column scale, then position.</summary>
    public static (Vector4 Row0, Vector4 Row1, Vector4 Row2) ComposeTrs(Vector3 position, Vector3 degrees, Vector3 scale)
    {
        var m = Vm(VmOp.ComposeTransform, 12, position.X, position.Y, position.Z, degrees.X, degrees.Y, degrees.Z,
            scale.X, scale.Y, scale.Z, BitConverter.Int32BitsToSingle(0));
        return (new(m[0], m[1], m[2], m[3]), new(m[4], m[5], m[6], m[7]), new(m[8], m[9], m[10], m[11]));
    }

    /// <summary>Decompose Transform of rows 0..2 (row 3 is 0, 0, 0, 1), with the quaternion of the rotation as the node
    /// gives it (identity when the matrix is not TRS, its rotation being zero).</summary>
    public static (Vector3 Position, Vector3 Rotation, Vector3 Scale, float Valid, Vector4 Quaternion) Decompose(Vector4 row0,
        Vector4 row1, Vector4 row2)
    {
        var d = Vm(VmOp.DecomposeM34, 12, row0.X, row0.Y, row0.Z, row0.W, row1.X, row1.Y, row1.Z, row1.W, row2.X, row2.Y, row2.Z, row2.W);
        var q = Vm(VmOp.QuaternionFromEuler, 4, d[4], d[5], d[6]);
        return (new(d[0], d[1], d[2]), new(d[4], d[5], d[6]), new(d[8], d[9], d[10]), d[11], new(q[0], q[1], q[2], q[3]));
    }

    /// <summary>One Decompose Transform output in the GPU operation's order (position, rotation, scale, valid,
    /// quaternion), as four lanes.</summary>
    public static float[] DecomposeOutput(Vector4 row0, Vector4 row1, Vector4 row2, int selector)
    {
        var d = Decompose(row0, row1, row2);
        return selector switch
        {
            0 => [d.Position.X, d.Position.Y, d.Position.Z, 0],
            1 => [d.Rotation.X, d.Rotation.Y, d.Rotation.Z, 0],
            2 => [d.Scale.X, d.Scale.Y, d.Scale.Z, 0],
            3 => [d.Valid, 0, 0, 0],
            _ => [d.Quaternion.X, d.Quaternion.Y, d.Quaternion.Z, d.Quaternion.W]
        };
    }
}
