#if LIBERAFX_CPU_RIBBON_EXPERIMENTAL_COMPONENTS
using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;

namespace LiberaFx.Unity
{
    // Testable private capture primitive, NOT material authorization.
    // Its source is the Unity CPU copy, which can differ from GPU contents.
    // Caller must prevent concurrent source mutation during this call.
    // On success the caller owns the result and must retain it until every
    // GPU use, including the upload, has provably completed.
    internal static class LiberaFxCpuRibbonTextureSnapshot
    {
        private static readonly Texture2D[] quarantine = new Texture2D[8];
        internal static bool TryCapture(Texture2D source, out Texture2D owned, out string error)
        {
            owned = null;
            error = null;
            try { UnityInstanceSession.RequireMainThread(); }
            catch (Exception exception) { error = "Snapshot must run on the Unity owner thread: " + exception.Message; return false; }
            var quarantineSlot = Array.FindIndex(quarantine, value => !value);
            if (quarantineSlot < 0 || !source || !source.isReadable || source.width < 1 || source.height < 1 ||
                source.width > 1024 || source.height > 1024 || source.mipmapCount != 1 ||
                source.format != TextureFormat.RGBA32 ||
                (source.graphicsFormat != GraphicsFormat.R8G8B8A8_UNorm &&
                 source.graphicsFormat != GraphicsFormat.R8G8B8A8_SRGB))
            {
                error = "Snapshot requires a readable RGBA32 texture, one mip and dimensions 1..1024.";
                return false;
            }
            Texture2D candidate = null;
            var uploadMayHaveStarted = false;
            try
            {
                var width = source.width;
                var height = source.height;
                var format = source.graphicsFormat;
                var filter = source.filterMode;
                var wrapU = source.wrapModeU;
                var wrapV = source.wrapModeV;
                var aniso = source.anisoLevel;
                // This overload returns an owned byte[] rather than a borrowed
                // NativeArray. It is an explicit CPU snapshot, not GPU readback.
                var bytes = source.GetRawTextureData();
                if (bytes == null || bytes.Length != width * height * 4)
                {
                    error = "Snapshot CPU pixel layout is unsupported.";
                    return false;
                }
                candidate = new Texture2D(width, height, TextureFormat.RGBA32, false,
                    format == GraphicsFormat.R8G8B8A8_UNorm) { hideFlags = HideFlags.HideAndDontSave };
                if (candidate.graphicsFormat != format)
                {
                    error = "Snapshot graphics format differs from the source.";
                    return false;
                }
                candidate.filterMode = filter;
                candidate.wrapModeU = wrapU;
                candidate.wrapModeV = wrapV;
                candidate.anisoLevel = aniso;
                candidate.LoadRawTextureData(bytes);
                quarantine[quarantineSlot] = candidate;
                uploadMayHaveStarted = true;
                candidate.Apply(false, true);
                owned = candidate;
                quarantine[quarantineSlot] = null;
                candidate = null;
                return true;
            }
            catch (Exception exception)
            {
                error = "Texture CPU snapshot failed: " + exception.Message;
                return false;
            }
            finally
            {
                if (candidate)
                {
                    if (!uploadMayHaveStarted) UnityEngine.Object.Destroy(candidate);
                }
            }
        }
    }
}
#endif
