using System.Runtime.InteropServices;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Services.Native;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #648: the value of an instruction whose inputs are numbers, for <see cref="IrPasses.FoldConstants"/>. Core calculates it, as it does when the effect plays; C# has no copy of the
/// operations (#291). Without Core's library this stops with its message (<see cref="CoreLibrary"/>): a conversion never gives other bytes because something is missing.
/// </summary>
internal static class CoreValues
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int VmFunction(ushort op, uint[] inputs, uint inputWords, [Out] uint[] result, uint resultWords, uint lanes, out uint failedLane);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int NodeFunction(byte[] typeId, uint[] inputs, uint inputWords, [Out] uint[] outputs, uint outputWords);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int GpuFunction(uint[] instruction, uint[] operands, uint[]? constants, uint constantWords, [Out] uint[] result);

    /// <summary>The words of a constant of the CPU (its flags, then its bits), or null where the instruction has to stay: an error, a number that is not finite, or a denormal one,
    /// which a thread of an engine may take for 0.</summary>
    /// <param name="types">The records of the calls: the id of the node type, the numbers of its inputs and results from byte 21, their types from 24 and 40.</param>
    public static uint[]? Cpu(IrInstruction item, IReadOnlyList<byte[]> types)
    {
        if (!item.Operation.HasNumber) return null;
        var number = item.Operation.Number;
        var node = item.Is(IrFlags.Ahead) && item.Words is [_, var record] ? types[(int)record] : null;
        if (node is null && number >= VmOperations.FirstSystemOp) return null;
        // In a branch the value exists only while the branch runs.
        if (item.Words is not [uint.MaxValue, ..]) return null;
        var reads = node is null ? VmOperations.Table[(int)number].Inputs : [.. node.Skip(24).Take(node[21]).Select(type => (VmType)type)];
        var gives = node is null ? VmOperations.Table[(int)number].Outputs : [.. node.Skip(40).Take(node[22]).Select(type => (VmType)type)];
        if (gives.Length != 1) return null;
        var inputs = new List<uint>();
        for (var input = 0; input < item.Inputs.Count; input++)
        {
            var (value, lane) = item.Inputs[input];
            var words = value.Words.AsSpan(1 + Math.Max(lane, 0), VmOperations.TypeWords[(int)reads[input]]).ToArray();
            if (reads[input] != VmType.Int32 && !words.All(IsPlain)) return null;
            inputs.AddRange(words);
        }
        var result = new uint[node is null ? VmOperations.Table[(int)number].ResultWords : VmOperations.TypeWords[(int)gives[0]]];
        var status = node is null ? Core<VmFunction>("libera_vm_evaluate")((ushort)number, [.. inputs], (uint)inputs.Count, result, (uint)result.Length, 1, out _)
            : Core<NodeFunction>("libera_builtin_node_evaluate")(node[..16], [.. inputs], (uint)inputs.Count, result, (uint)result.Length);
        // Core gives 0 for a wrong value and does not say so here. Such a call stays, so the author is told in play.
        if (node is not null && result.Contains(0u) && VmNodes.Ahead[new(node.AsSpan(0, 16), bigEndian: true)]) return null;
        return status == 0 && (gives[0] == VmType.Int32 || result.All(IsPlain)) ? [0, .. result] : null;
    }

    /// <summary>
    /// The words of a constant of the GPU, or null where the instruction has to stay. Only operations of which every driver has to give the same bits: no division, no root, no sine, no
    /// Multiply-Add (fused or not), and no -0, where drivers differ as well.
    /// </summary>
    public static uint[]? Gpu(IrInstruction item)
    {
        if (item.Operation.Op is not (IrOp.Add or IrOp.Subtract or IrOp.Multiply or IrOp.Min or IrOp.Max or IrOp.Clamp or IrOp.Saturate or IrOp.Abs or IrOp.Compose or IrOp.Select or IrOp.GreaterThan or IrOp.LessThan))
            return null;
        static bool IsSure(uint word) => IsPlain(word) && word != 0x8000_0000;
        var instruction = new uint[] { item.Operation.Number | (uint)item.ValueType << 16, GpuEncodedKernel.NoOperand, GpuEncodedKernel.NoOperand, GpuEncodedKernel.NoOperand, GpuEncodedKernel.NoOperand, GpuEncodedKernel.NoOperand, item.Aux, item.Integer };
        var operands = new uint[16];
        for (var input = 0; input < item.Inputs.Count; input++)
        {
            if (item.Inputs[input] is not { Lane: IrOperand.Whole, Value: var value }) return null;
            var lanes = (int)GpuEncodedKernel.Lanes(value.ValueType);
            var words = GpuOperationRegistry.Float(value.ValueType) ? value.ImmediateBits[..lanes] : [value.Integer];
            if (GpuOperationRegistry.Float(value.ValueType))
                foreach (var word in words)
                    if (!IsSure(word)) return null;
            instruction[2 + input] = GpuEncodedKernel.Operand((uint)input * 4, value.ValueType, constant: false);
            words.CopyTo(operands.AsSpan(input * 4));
        }
        var result = new uint[4];
        if (Core<GpuFunction>("libera_gpu_pure_operation")(instruction, operands, null, 0, result) != 0) return null;
        if (!GpuOperationRegistry.Float(item.ValueType)) return [0, result[0], 0, 0, 0, 0];
        var made = result[..(int)GpuEncodedKernel.Lanes(item.ValueType)];
        return made.All(IsSure) ? [0, 0, .. made, .. new uint[4 - made.Length]] : null;
    }

    // A library that is there and is the wrong one says so too, in place of an exception that no command expects.
    private static T Core<T>(string name) where T : Delegate
    {
        try { return CoreLibrary.Function<T>(name); }
        catch (Exception error) when (error is DllNotFoundException or BadImageFormatException or EntryPointNotFoundException)
        {
            throw new InvalidOperationException($"LIBERA FX cannot use its native Core (liberafx_native): {error.Message} It has to be the one that ships beside the editor and the converter, for this computer and of the same version. Reinstall LIBERA FX.", error);
        }
    }

    /// <summary>A finite number that is no denormal one.</summary>
    private static bool IsPlain(uint word) => float.IsFinite(BitConverter.UInt32BitsToSingle(word)) && !float.IsSubnormal(BitConverter.UInt32BitsToSingle(word));
}
