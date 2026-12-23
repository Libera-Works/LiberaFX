using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>#390: a server without graphics (-nographics, a dedicated server build). Effects advance, end and send their
    /// Signals there; nothing is made to be drawn and nothing runs on the GPU. The device is asked once, the first time that an
    /// effect plays: Play is on the main thread, where Unity allows the question, so read this from what Play reaches only.</summary>
    internal static class LiberaFxGraphics
    {
        internal static readonly bool Missing = SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null;

        // A server plays the same effect again and again: each package is told of once.
        private static readonly HashSet<string> told = new HashSet<string>(StringComparer.Ordinal);

        /// <summary>Warns, without graphics, when the CPU side of this effect reads values that come back from the GPU.</summary>
        internal static void WarnOfEmptyValues(NativeSpawnableHost host, UnityEngine.Object package, UnityEngine.Object owner)
        {
            if (!Missing || !told.Add(package.name)) return;
            if (host.GetNoGraphicsWarning(out var warning) == NativeResult.Ok && warning.Length != 0)
                Debug.LogWarning("LiberaFx: " + package.name + ": " + warning, owner);
        }
    }
}
