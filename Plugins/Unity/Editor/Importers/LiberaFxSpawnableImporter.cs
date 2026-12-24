using System;
using System.Collections.Generic;
using System.IO;
using LiberaFx.Unity;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // The supported package extension and LFXP envelope must agree.
    [ScriptedImporter(6, new[] { "lfxp" })]
    public sealed partial class LiberaFxSpawnableImporter : ScriptedImporter
    {
        [SerializeField] private LiberaFxUnityRenderAssetBinding[] resourceOverrides = Array.Empty<LiberaFxUnityRenderAssetBinding>();
        [SerializeField] private LiberaFxUnityMaterialBinding[] materialOverrides = Array.Empty<LiberaFxUnityMaterialBinding>();
        // #244: the library bound to each soft Point Set library slot (entry i = slot i).
        [SerializeField] private LiberaFxLibraryAsset[] softLibraries = Array.Empty<LiberaFxLibraryAsset>();

        public override void OnImportAsset(AssetImportContext context)
        {
            try
            {
                var bytes = File.ReadAllBytes(context.assetPath);
                ValidateBytes(bytes);
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.name = Path.GetFileNameWithoutExtension(context.assetPath);
                asset.SetPackageBytes(bytes);
                ResolvePackageBindings(bytes, context, out var resolvedAssets, out var resolvedMaterials);
                asset.SetResolvedBindings(resolvedAssets, resourceOverrides, resolvedMaterials, materialOverrides);
                ReportDependencies(asset, bytes, context);
                BindSoftLibraries(asset, bytes, context);
                BindTextures(asset, bytes, context);
                // Preserve the established local ID so scene/prefab references survive reimport.
                context.AddObjectToAsset("package", asset);
                context.SetMainObject(asset);
            }
            catch (Exception error)
            {
                context.LogImportError("LIBERA FX import failed: " + error.Message);
            }
        }

        public static void ResolvePackageBindings(byte[] bytes, AssetImportContext context,
            out LiberaFxUnityRenderAssetBinding[] resolvedAssets,
            out LiberaFxUnityMaterialBinding[] resolvedMaterials)
        {
            var assets = new List<LiberaFxUnityRenderAssetBinding>();
            var materials = new List<LiberaFxUnityMaterialBinding>();
            // #450: Core lists them, as for a transferred package: the texture of a sprite too, not only what a model names.
            foreach (var (kind, identity) in LiberaFxAssetOverride.EngineAssets(bytes))
            {
                var found = LoadEngineObject(identity, context, out _);
                if (kind == LiberaFxAssetOverride.MaterialKind)
                {
                    if (found is Material material)
                        materials.Add(new LiberaFxUnityMaterialBinding
                        {
                            assetIdentity = identity,
                            material = material,
                            parameterMappings = Array.Empty<LiberaFxUnityMaterialPropertyBinding>()
                        });
                    continue;
                }
                var mesh = found as Mesh ?? (found is GameObject prefab ? prefab.GetComponentInChildren<MeshFilter>()?.sharedMesh : null);
                var texture = found as Texture2D;
                if (mesh == null && texture == null || assets.Exists(item => item.assetIdentity == identity)) continue;
                assets.Add(new LiberaFxUnityRenderAssetBinding { assetIdentity = identity, mesh = mesh, texture = texture });
            }
            resolvedAssets = assets.ToArray();
            resolvedMaterials = materials.ToArray();
        }

        private static UnityEngine.Object LoadEngineObject(string identity, AssetImportContext context, out string assetPath)
        {
            var obj = LiberaFxEngineAssetIdentity.LoadInEditor(identity, out assetPath);
            if (obj != null && context != null) context.DependsOnSourceAsset(assetPath);
            return obj;
        }

        // #203 stage C / #217 (dependency-graph.md §7): the dependency table at import, and the hard dependencies Unity
        // cannot resolve: the table's engine resources (LiberaFxEffectAsset.CheckDependencies), then an engine asset a
        // renderer names that is neither in the project nor replaced by an override.
        private void ReportDependencies(LiberaFxEffectAsset asset, byte[] bytes, AssetImportContext context)
        {
            var summary = LiberaFxPackage.DescribeDependencies(LiberaFxPackage.ReadDependencies(bytes));
            if (summary.Length > 0) Debug.Log($"LIBERA FX: {context.assetPath} {summary}");
            var reported = new HashSet<string>(StringComparer.Ordinal);
            foreach (var problem in asset.CheckDependencies(context.assetPath))
                if (reported.Add(problem)) context.LogImportWarning("LIBERA FX: " + problem);
            foreach (var (_, identity) in LiberaFxAssetOverride.EngineAssets(bytes))
            {
                bool Covered(string key) =>
                    LiberaFxEngineAssetIdentity.LoadInEditor(key, out _) != null ||
                    Array.Exists(resourceOverrides ?? Array.Empty<LiberaFxUnityRenderAssetBinding>(), b => b.assetIdentity == key && (b.mesh || b.texture)) ||
                    Array.Exists(materialOverrides ?? Array.Empty<LiberaFxUnityMaterialBinding>(), b => b.assetIdentity == key && b.material);
                if (!Covered(identity) && reported.Add(LiberaFxEffectAsset.MissingText(context.assetPath, identity)))
                    context.LogImportWarning("LIBERA FX: " + LiberaFxEffectAsset.MissingText(context.assetPath, identity));
            }
        }

        internal static void ValidateBytes(byte[] bytes)
        {
            if (!HasSignature(bytes, "LFXP"))
                throw new InvalidDataException("Expected a compiled .lfxp package (LFXP signature).");
            // #97: an exported package names the engine its asset references are for (Name.<engine>.lfxp).
            // The Core loader reads it (#139: libera_package_read_info), not a second header parser.
            LiberaFxPackageInfo info;
            try { info = LiberaFxPackage.ReadInfo(bytes); }
            catch (InvalidOperationException error) { throw new InvalidDataException(error.Message); }
            if (info.TargetEngine.Length > 0 && info.TargetEngine != "Unity")
                throw new InvalidDataException("This package was exported for '" + info.TargetEngine +
                    "', not Unity. Import the .unity.lfxp file the editor wrote.");
            using (var validation = new NativeSpawnableHost(bytes)) { }
        }

        private static bool HasSignature(byte[] bytes, string signature)
        {
            return bytes != null && bytes.Length >= 4 &&
                bytes[0] == signature[0] && bytes[1] == signature[1] &&
                bytes[2] == signature[2] && bytes[3] == signature[3];
        }

        // #244: the library bound to each soft Point Set library slot (entry i = slot i), set in these import settings or by a
        // .lfxbundle import. Nothing is searched: an unbound slot is reported with the library's name, id and output, and
        // the effect waits (NotReady) until it is bound. A library that does not fit (another output name or point kind)
        // is refused with the reason.
        private void BindSoftLibraries(LiberaFxEffectAsset asset, byte[] bytes, AssetImportContext context)
        {
            var slots = LiberaFxPackage.ReadLibrarySlots(bytes);
            var bound = new LazyLoadReference<LiberaFxLibraryAsset>[slots.Length];
            for (var index = 0; index < slots.Length; ++index)
            {
                var library = index < softLibraries.Length ? softLibraries[index] : null;
                if (library == null)
                {
                    context.LogImportWarning($"LIBERA FX: {asset.name} reads the soft Point Set library {slots[index]}, which is not bound: set Soft Libraries {index} in the import settings (or import the effect's .lfxbundle). It waits (NotReady) until then.");
                    continue;
                }
                var path = AssetDatabase.GetAssetPath(library);
                if (!string.IsNullOrEmpty(path)) context.DependsOnSourceAsset(path);
                var file = string.IsNullOrEmpty(path) ? library.LibraryBytes : File.ReadAllBytes(path);
                if (LiberaFxPackage.BindLibrary(bytes, index, file, out var refused) == null)
                {
                    context.LogImportError($"LIBERA FX: {asset.name}: {refused}");
                    continue;
                }
                bound[index] = new LazyLoadReference<LiberaFxLibraryAsset>(library);
            }
            asset.SetSoftLibraries(bound);
        }

        /// <summary>#244: binds library to soft library slot `slot` and reimports; false, with error saying why, when it
        /// does not fit (another output name or point kind) or the package has no such slot.</summary>
        public bool SetSoftLibrary(int slot, LiberaFxLibraryAsset library, out string error)
        {
            error = "";
            var bytes = File.ReadAllBytes(assetPath);
            var slots = LiberaFxPackage.ReadLibrarySlots(bytes);
            if (slot < 0 || slot >= slots.Length)
            {
                error = $"The effect has {slots.Length} soft library slot(s); there is no slot {slot}.";
                return false;
            }
            if (library != null && LiberaFxPackage.BindLibrary(bytes, slot, library.LibraryBytes, out error) == null) return false;
            if (softLibraries.Length < slots.Length) Array.Resize(ref softLibraries, slots.Length);
            softLibraries[slot] = library;
            EditorUtility.SetDirty(this);
            SaveAndReimport();
            return true;
        }

        public LiberaFxLibraryAsset[] SoftLibraries => softLibraries;
    }
}
