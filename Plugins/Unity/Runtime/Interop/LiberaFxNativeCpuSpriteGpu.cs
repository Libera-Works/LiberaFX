using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    internal static unsafe class NativeCpuSpriteGpu
    {
        internal const uint PositionNone = 0, PositionParticle = 1, PositionDrawnParticle = 2;
        internal const uint SizeNone = 0, SizeParticle = 1, SizeConstant = 2;
        internal const uint DrawStringGpuRenderFallback = 4, DrawStringBoundsFallback = 5;
        internal const uint ListPacket = 10, ListInputs = 11;

        internal static void Require(NativeResult result, string call)
        {
            if (result != 0) throw new InvalidOperationException(call + " failed: " + result);
        }
    }
}
