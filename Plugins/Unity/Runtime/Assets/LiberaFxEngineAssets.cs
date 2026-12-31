using System.Collections.Generic;
using System.Text;

namespace LiberaFx.Unity
{
    /// <summary>The engine assets that a package names.</summary>
    internal static class LiberaFxEngineAssets
    {
        // LIBERA_ENGINE_ASSET_* (liberafx/Package.h).
        internal const uint ModelKind = 0, TextureKind = 1, MaterialKind = 2;

        /// <summary>Every engine asset the package names, in every scope and renderer (LIBERA_ENGINE_ASSET_* kind and identity).</summary>
        internal static IEnumerable<(uint Kind, string Identity)> Of(byte[] package)
        {
            if (EngineAssetCount(package, out var count) != NativeResult.Ok) yield break;
            var buffer = new byte[512];
            for (var index = 0u; index < count; ++index)
            {
                var result = EngineAsset(package, index, out var kind, buffer, out var bytes);
                if (result == NativeResult.InsufficientWork)
                {
                    buffer = new byte[checked((int)bytes)];
                    result = EngineAsset(package, index, out kind, buffer, out bytes);
                }
                if (result == NativeResult.Ok) yield return (kind, Encoding.UTF8.GetString(buffer, 0, (int)bytes));
            }
        }

        // An iterator has no pointers in C# 9.
        private static unsafe NativeResult EngineAssetCount(byte[] package, out uint count)
        {
            fixed (byte* bytes = package) return LiberaNative.libera_package_engine_asset_count(bytes, (ulong)package.LongLength, out count);
        }

        private static unsafe NativeResult EngineAsset(byte[] package, uint index, out uint kind, byte[] buffer, out ulong byteCount)
        {
            fixed (byte* bytes = package, path = buffer)
                return LiberaNative.libera_package_engine_asset(bytes, (ulong)package.LongLength, index, out kind, path, (ulong)buffer.Length,
                    out byteCount);
        }
    }
}
