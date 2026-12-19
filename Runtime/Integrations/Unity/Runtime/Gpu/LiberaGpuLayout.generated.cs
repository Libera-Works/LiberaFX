// Generated from Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
namespace LiberaFx.Unity
{
    /// <summary>The GPU particle record (docs/design/particle-layout.md), in bytes.</summary>
    internal static class LiberaGpuLayout
    {
        internal const int ParticleStride = 80;
        internal const int ParticleWords = 20;
        internal const int PositionOffset = 0;
        internal const int VelocityOffset = 16;
        internal const int ColorOffset = 32;
        internal const int SizeOffset = 48;
        internal const int RotationOffset = 56;
        internal const int AgeOffset = 12;
        internal const int LifetimeOffset = 28;
        internal const int AliveOffset = 68;
        internal const int SeedOffset = 64;
        internal const int Custom0Offset = 60;
        internal const int Custom1Offset = 72;
        internal const int Custom2Offset = 76;
    }
}
