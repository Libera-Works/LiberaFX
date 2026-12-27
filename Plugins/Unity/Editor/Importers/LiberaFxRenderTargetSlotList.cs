using System;
using System.IO;
using UnityEditor;

namespace LiberaFx.Unity.Editor
{
    /// <summary>#589 (docs/design/slot-list-binary.md): the project's render target slots as the block that a game reads. The importer of
    /// project.lfxsettings uses it; a build script of your own can too.</summary>
    public static class LiberaFxRenderTargetSlotList
    {
        /// <summary>json: the editor's project.lfxsettings, a RenderTargets.json or an array of slots. Without a list: the default slots.
        /// For LiberaFxRenderTargetSlots.SetSlotDefinitions of the same version of LIBERA FX. Throws with the slot and the value that is wrong.</summary>
        public static byte[] Convert(string json) => LiberaFxRenderTargetSlots.Convert(json ?? throw new ArgumentNullException(nameof(json)));
    }

    // A project.lfxsettings came, changed or went: what draws from now on has its slots.
    internal sealed class LiberaFxRenderTargetSlotPostprocessor : AssetPostprocessor
    {
        private static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            if (Any(imported) || Any(deleted) || Any(moved)) LiberaFxRenderTargetSlots.ReloadProjectSlots();
        }

        private static bool Any(string[] paths) =>
            Array.Exists(paths, path => string.Equals(Path.GetExtension(path), ".lfxsettings", StringComparison.OrdinalIgnoreCase));
    }
}
