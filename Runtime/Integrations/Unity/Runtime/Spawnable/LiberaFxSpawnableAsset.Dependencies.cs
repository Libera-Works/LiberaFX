using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #217 (dependency-graph.md §7): the hard dependencies of the package's dependency table. A Unity export names
    // each engine resource by its identity (GUID:local id, or a project path); the import resolves them into this
    // asset's bindings, which are Unity's own hard references, so a build carries them. Nothing is loaded here.
    public sealed partial class LiberaFxSpawnableAsset
    {
        /// <summary>
        /// The unresolved hard dependencies, one line each: an engine resource of the table that neither an import
        /// binding nor an override provides (in the editor: that is not in the project either), and a resource the
        /// package names only by its display name (it was not exported for Unity). Embedded effects are inside the
        /// package. Empty when every hard dependency is there.
        /// </summary>
        public IReadOnlyList<string> CheckDependencies() => CheckDependencies(name);

        internal IReadOnlyList<string> CheckDependencies(string label)
        {
            var problems = new List<string>();
            if (packageBytes == null || packageBytes.Length == 0) return problems;
            IReadOnlyList<LiberaFxPackageDependency> table;
            try { table = LiberaFxPackage.ReadDependencies(packageBytes); }
            catch (InvalidOperationException) { return problems; }
            var checkedIdentities = new HashSet<string>(StringComparer.Ordinal);
            foreach (var item in table)
            {
                if (item.Kind != LiberaFxDependencyKind.Resource || item.Strength != LiberaFxDependencyStrength.Hard) continue;
                if (IsUnityIdentity(item.Name))
                {
                    if (checkedIdentities.Add(item.Name) && !HasAsset(item.Name))
                        problems.Add(MissingText(label, item.Name));
                }
                else if (item.Id != Guid.Empty && !item.Name.StartsWith("builtin:", StringComparison.Ordinal))
                    problems.Add($"{label} references the resource '{item.Name}' ({item.Id:D}), but the package names no Unity asset for it. " +
                                 "Bind the resource to a Unity asset in the editor and export the effect for Unity again.");
            }
            return problems;
        }

        internal static string MissingText(string label, string identity) =>
            $"{label} needs {identity}, which does not exist in this project. Restore it, export the effect for this project again, or set a resource override.";

        // A Unity asset identity: a project path, a {"guid":...} binding, or guid[:localId].
        internal static bool IsUnityIdentity(string identity)
        {
            if (string.IsNullOrEmpty(identity)) return false;
            if (identity.StartsWith("Assets/", StringComparison.Ordinal) || identity.StartsWith("Packages/", StringComparison.Ordinal) ||
                identity.StartsWith("{", StringComparison.Ordinal))
                return true;
            var colon = identity.IndexOf(':');
            return Guid.TryParse(colon > 0 ? identity.Substring(0, colon) : identity, out var guid) && guid != Guid.Empty;
        }

        private bool HasAsset(string identity)
        {
            foreach (var list in new[] { autoResolvedAssets, resourceOverrides })
                if (list != null)
                    foreach (var binding in list)
                        if (binding != null && binding.assetIdentity == identity && (binding.mesh || binding.texture)) return true;
            foreach (var list in new[] { autoResolvedMaterials, materialOverrides })
                if (list != null)
                    foreach (var binding in list)
                        if (binding != null && binding.assetIdentity == identity && binding.material) return true;
#if UNITY_EDITOR
            return LiberaFxEngineAssetIdentity.Exists(identity);
#else
            return false;
#endif
        }
    }
}
