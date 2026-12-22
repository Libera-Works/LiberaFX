using System;
using System.IO;
using UnityEditor;

namespace LiberaFx.Unity.Editor
{
    /// <summary>#327: the converter wrote the project's own interpreter again; effects played from now on use it.</summary>
    internal sealed class LiberaFxProjectShaderPostprocessor : AssetPostprocessor
    {
        private static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            if (Any(imported) || Any(deleted) || Any(moved)) LiberaFxProjectShaders.Reset();
        }

        private static bool Any(string[] paths) =>
            Array.Exists(paths, path => Path.GetFileName(path).StartsWith("LiberaProject", StringComparison.Ordinal));
    }
}
