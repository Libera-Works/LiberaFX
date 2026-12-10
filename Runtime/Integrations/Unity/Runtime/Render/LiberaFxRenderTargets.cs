using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The Target a renderer sits under (docs/design/post-process.md §2.1). Every renderer entry of a package
    /// carries "target": {"kind": "framebuffer"} or {"kind": "renderTexture", "slot": "&lt;name&gt;"} (CPU particle
    /// entries, Ribbon draws, GPU renderer bindings and GPU topology draws), plus "blend" when the renderer overrides
    /// its slot's blend (#129). A missing target (JsonUtility leaves kind empty) is the framebuffer. Draw order
    /// (#130): "group" (Framebuffer: index into the scope's sortGroups) and "order" (dense rank in the scope x target x
    /// group, also the order within a slot); absent reads as 0 (LiberaFxDrawOrder.cs).
    /// </summary>
    [Serializable] internal sealed class LiberaFxRenderTargetPayload
    {
        public string kind;
        public string slot;
        public string blend;
        public int group;
        public int order;
    }

    internal sealed partial class LiberaFxUnityBindingLookup
    {
        // Renderer kind and slot pairs whose skip notice this package (this lookup) already logged.
        private readonly HashSet<string> skippedRenderTargets = new HashSet<string>(StringComparer.Ordinal);

        /// <summary>
        /// Validates a renderer's target. Sprites with a Procedural Material or the default sprite material draw into
        /// their slot (LiberaFxRenderTargetSprites.cs); other renderers under a Render Texture target (models, ribbons,
        /// metaballs, Engine Material sprites: post-process.md §5 R4) are skipped, never drawn into the scene: this
        /// returns true for them and logs each renderer kind and slot once per package. A slot the project does not
        /// define (LiberaFxRenderTargetSlots) is an error.
        /// </summary>
        internal bool SkipsRenderTarget(LiberaFxRenderTargetPayload target, bool drawsIntoSlots = false, string renderer = "A renderer")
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
            if (LiberaFxRenderTargetSlots.Find(target.slot) == null)
                throw new InvalidOperationException("This project has no render target slot '" + target.slot +
                    "' (Resources/LiberaRenderTargets.json or LiberaFxRenderTargetSlots.SetSlotDefinitions): define it as in the editor's project settings.");
            if (drawsIntoSlots) return false;
            if (skippedRenderTargets.Add(renderer + "|" + target.slot))
                Debug.LogWarning("LiberaFX: " + renderer + " under the render target slot '" + target.slot + "' is not drawn yet (only " +
                    "sprites with Procedural or default materials draw into render targets); it is skipped and never drawn into the scene.");
            return true;
        }
    }
}
