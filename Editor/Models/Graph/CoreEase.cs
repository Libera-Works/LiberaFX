using System.Runtime.InteropServices;
using LiberaFx.Services.Native;

namespace LiberaFx.Models.Graph;

/// <summary>#448: the curve of an Ease node for its picture, from the nodes that Core runs; C# keeps no copy of the shapes.</summary>
public static class CoreEase
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int EvaluateFunction(byte[] typeId, float[] inputs, uint inputWords, [Out] float[] outputs, uint outputWords);

    /// <summary>The values at 0 to 1 in equal steps, or null where Core cannot calculate them. A speed that is not a number gives 0 (#581).</summary>
    public static float[]? Curve(int type, float startSpeed, float endSpeed, int points)
    {
        var evaluate = CoreLibrary.Function<EvaluateFunction>("libera_builtin_node_evaluate");
        byte[] node = [0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44, 0, 0, 0, 0, 0, (byte)(type == EaseSchema.Speeds ? 0x42 : 0x3a)];
        var values = new float[points];
        var one = new float[1];
        for (var index = 0; index < points; index++)
        {
            var t = index / (points - 1f);
            float[] inputs = type == EaseSchema.Speeds ? [t, startSpeed, endSpeed] : [t, type];
            if (evaluate(node, inputs, (uint)inputs.Length, one, 1) != 0) return null;
            values[index] = one[0];
        }
        return values;
    }
}
