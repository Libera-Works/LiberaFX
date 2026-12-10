using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The Target a renderer sits under (docs/design/post-process.md §2.1). Every renderer entry of a package
    /// carries "target": {"kind": "framebuffer"} or {"kind": "renderTexture", "slot": "&lt;name&gt;"} (CPU particle
    /// entries, Ribbon draws, GPU renderer bindings and GPU topology draws). A missing target (JsonUtility leaves
    /// kind empty) is the framebuffer. Draw order (#130): "group" (Framebuffer: index into the scope's sortGroups) and
    /// "order" (dense rank in the scope x target x group); absent reads as 0 (LiberaFxDrawOrder.cs).
    /// </summary>
    [Serializable] internal sealed class LiberaFxRenderTargetPayload
    {
        public string kind;
        public string slot;
        public int group;
        public int order;
    }

    internal sealed partial class LiberaFxUnityBindingLookup
    {
        // Slots whose skip notice this package (this lookup) already logged.
        private readonly HashSet<string> skippedRenderTargets = new HashSet<string>(StringComparer.Ordinal);

        /// <summary>
        /// Render targets are not implemented in Unity yet (post-process.md §5 R3). Until then a renderer under a
        /// Render Texture target is skipped: it is not drawn into the scene. Returns true for such a renderer and
        /// logs each slot once per package. R3 replaces this skip with drawing into the slot's texture.
        /// </summary>
        internal bool SkipsRenderTarget(LiberaFxRenderTargetPayload target)
        {
            if (target == null || string.IsNullOrEmpty(target.kind)) return false;
            if (target.kind == "framebuffer")
            {
                if (!string.IsNullOrEmpty(target.slot))
                    throw new InvalidOperationException("A Framebuffer renderer target names a slot.");
                return false;
            }
            if (target.kind != "renderTexture" || string.IsNullOrEmpty(target.slot) || target.slot.Length > 256)
                throw new InvalidOperationException("Renderer target '" + target.kind + "' is invalid.");
            if (skippedRenderTargets.Add(target.slot))
                Debug.LogWarning("LiberaFX: render target '" + target.slot + "' not supported in this engine yet; renderer skipped");
            return true;
        }
    }
}
