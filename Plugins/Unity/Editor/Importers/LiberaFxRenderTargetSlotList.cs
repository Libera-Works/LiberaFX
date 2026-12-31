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
        public static unsafe byte[] Convert(string json)
        {
            var text = System.Text.Encoding.UTF8.GetBytes(json ?? throw new ArgumentNullException(nameof(json)));
            if (text.Length == 0) throw new InvalidOperationException("The render target slot list is empty.");
            var block = new byte[BlockBytes];
            var message = stackalloc byte[1024];
            message[0] = 0;
            NativeResult result;
            uint size;
            fixed (byte* source = text)
            fixed (byte* target = block)
                result = LiberaNative.libera_render_target_slots_convert(source, (ulong)text.Length, target, (uint)block.Length, out size, message, 1024);
            if (result != 0) throw LiberaFxRenderTargetSlots.Refused(result, message);
            Array.Resize(ref block, (int)size);
            return block;
        }

        private const int BlockBytes = 808;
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
