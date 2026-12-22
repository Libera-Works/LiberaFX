using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    [CreateAssetMenu(menuName = "LiberaFx/Spawnable Package", fileName = "SpawnableEffect")]
    public sealed partial class LiberaFxEffectAsset : ScriptableObject
    {
        [SerializeField] private byte[] packageBytes;
        [SerializeField] private LiberaFxUnityRenderAssetBinding[] autoResolvedAssets = Array.Empty<LiberaFxUnityRenderAssetBinding>();
        [SerializeField] private LiberaFxUnityRenderAssetBinding[] resourceOverrides = Array.Empty<LiberaFxUnityRenderAssetBinding>();
        [SerializeField] private LiberaFxUnityMaterialBinding[] autoResolvedMaterials = Array.Empty<LiberaFxUnityMaterialBinding>();
        [SerializeField] private LiberaFxUnityMaterialBinding[] materialOverrides = Array.Empty<LiberaFxUnityMaterialBinding>();
        // #215/#244: the library bound to each soft Point Set library slot (entry i = slot i). The .lfxp importer's settings
        // (or a .lfxbundle import) set it; nothing is searched.
        [SerializeField] private LazyLoadReference<LiberaFxLibraryAsset>[] softLibraries = Array.Empty<LazyLoadReference<LiberaFxLibraryAsset>>();

        public LazyLoadReference<LiberaFxLibraryAsset>[] SoftLibraries => softLibraries;

        /// <summary>#244: the package bytes with every soft library slot bound to its SoftLibraries entry (loading lazy entries
        /// that are not loaded). Null, with error naming the slot's library, id and output, when a slot is unbound or its
        /// library does not fit. A package without slots is returned as it is.</summary>
        public byte[] BindSoftLibraries(byte[] bytes, out string error) => BindSoftLibraries(bytes, out error, out _);

        /// <summary>The same; unbound says that a slot has no library yet, not that a library cannot be loaded or does not fit.</summary>
        internal byte[] BindSoftLibraries(byte[] bytes, out string error, out bool unbound)
        {
            error = "";
            unbound = false;
            var slots = LiberaFxPackage.ReadLibrarySlots(bytes);
            for (var index = 0; index < slots.Length; ++index)
            {
                var set = index < softLibraries.Length && softLibraries[index].isSet;
                var library = set ? softLibraries[index].asset : null;
                if (set && library == null)
                {
                    error = $"{name} reads the soft Point Set library {slots[index]}, but the asset that Soft Libraries {index} refers to cannot be loaded: it is missing, or the AssetBundle that holds it is not loaded yet.";
                    return null;
                }
                if (library == null)
                {
                    unbound = true;
                    error = $"{name} reads the soft Point Set library {slots[index]}, which is not bound: set Soft Libraries {index} in the .lfxp import settings (or import the effect's .lfxbundle).";
                    return null;
                }
                bytes = LiberaFxPackage.BindLibrary(bytes, index, library.LibraryBytes, out error);
                if (bytes == null) return null;
            }
            return bytes;
        }
        /// <summary>Whether the first count slots are set; the start says when a library cannot be loaded.</summary>
        internal bool HasSoftLibraries(uint count)
        {
            if (softLibraries.Length < count) return false;
            for (var index = 0; index < count; ++index)
                if (!softLibraries[index].isSet) return false;
            return true;
        }

        public void SetSoftLibraries(LazyLoadReference<LiberaFxLibraryAsset>[] libraries) =>
            softLibraries = libraries ?? Array.Empty<LazyLoadReference<LiberaFxLibraryAsset>>();

        public byte[] PackageBytes => packageBytes;
        public LiberaFxUnityRenderAssetBinding[] AutoResolvedAssets => autoResolvedAssets;
        public LiberaFxUnityRenderAssetBinding[] ResourceOverrides => resourceOverrides;
        public LiberaFxUnityMaterialBinding[] AutoResolvedMaterials => autoResolvedMaterials;
        public LiberaFxUnityMaterialBinding[] MaterialOverrides => materialOverrides;

        // #203 stage C: a development player logs the dependency table when Unity loads the asset (the editor logs it,
        // and warns about unresolved engine assets, at import).
        private void OnEnable()
        {
            if (Application.isEditor || !Debug.isDebugBuild || packageBytes == null || packageBytes.Length == 0) return;
            try
            {
                var summary = LiberaFxPackage.DescribeDependencies(LiberaFxPackage.ReadDependencies(packageBytes));
                if (summary.Length > 0) Debug.Log($"LIBERA FX: {name} {summary}");
                // #217: the hard dependencies the build carries (the bindings import resolved) or misses.
                foreach (var problem in CheckDependencies()) Debug.LogWarning("LIBERA FX: " + problem);
            }
            catch (InvalidOperationException) { }
        }

        // #192: true the first time for this text, until the package is another one: the log has a fault of the effect once, not
        // once for each component that plays it.
        [NonSerialized] private readonly System.Collections.Generic.HashSet<string> told = new System.Collections.Generic.HashSet<string>();
        internal bool TellOnce(string text) => told.Add(text);

        public void SetPackageBytes(byte[] bytes)
        {
            packageBytes = bytes;
            told.Clear();
        }

        public void SetResolvedBindings(
            LiberaFxUnityRenderAssetBinding[] resolvedAssets,
            LiberaFxUnityRenderAssetBinding[] overrides,
            LiberaFxUnityMaterialBinding[] resolvedMaterials,
            LiberaFxUnityMaterialBinding[] overrideMaterials)
        {
            autoResolvedAssets = resolvedAssets ?? Array.Empty<LiberaFxUnityRenderAssetBinding>();
            resourceOverrides = overrides ?? Array.Empty<LiberaFxUnityRenderAssetBinding>();
            autoResolvedMaterials = resolvedMaterials ?? Array.Empty<LiberaFxUnityMaterialBinding>();
            materialOverrides = overrideMaterials ?? Array.Empty<LiberaFxUnityMaterialBinding>();
        }
    }
}
