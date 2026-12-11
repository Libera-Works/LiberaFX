#if UNITY_EDITOR
using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // How the editor resolves an engine asset identity a package names: a project path, a {"guid":...} binding, or
    // guid[:localId]; the main asset at that path. The importer's auto-resolved bindings (LiberaFxSpawnableImporter)
    // and the asset override check (#141, LiberaFxAssetOverride.GameHasAsset) share it.
    internal static class LiberaFxEngineAssetIdentity
    {
        internal static UnityEngine.Object LoadInEditor(string identity, out string assetPath)
        {
            assetPath = null;
            if (string.IsNullOrEmpty(identity)) return null;
            if (identity.StartsWith("Assets/", StringComparison.Ordinal) ||
                identity.StartsWith("Packages/", StringComparison.Ordinal))
            {
                assetPath = identity;
            }
            else if (identity.StartsWith("{", StringComparison.Ordinal))
            {
                try
                {
                    var parsed = JsonUtility.FromJson<GuidBinding>(identity);
                    if (parsed != null && !string.IsNullOrEmpty(parsed.guid))
                        assetPath = UnityEditor.AssetDatabase.GUIDToAssetPath(parsed.guid);
                }
                catch (ArgumentException) { }
            }
            else
            {
                var colon = identity.IndexOf(':');
                var guidPart = colon > 0 ? identity.Substring(0, colon) : identity;
                if (Guid.TryParse(guidPart, out var parsedGuid) && parsedGuid != Guid.Empty)
                    assetPath = UnityEditor.AssetDatabase.GUIDToAssetPath(parsedGuid.ToString("N"));
            }
            return string.IsNullOrEmpty(assetPath) ? null : UnityEditor.AssetDatabase.LoadMainAssetAtPath(assetPath);
        }

        [Serializable] private sealed class GuidBinding { public string guid; }
    }
}
#endif
