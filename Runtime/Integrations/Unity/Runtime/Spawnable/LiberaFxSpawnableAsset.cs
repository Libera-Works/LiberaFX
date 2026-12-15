using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    [CreateAssetMenu(menuName = "LiberaFx/Spawnable Package", fileName = "SpawnableEffect")]
    public sealed partial class LiberaFxSpawnableAsset : ScriptableObject
    {
        [SerializeField] private byte[] packageBytes;
        [SerializeField] private LiberaFxUnityRenderAssetBinding[] autoResolvedAssets = Array.Empty<LiberaFxUnityRenderAssetBinding>();
        [SerializeField] private LiberaFxUnityRenderAssetBinding[] resourceOverrides = Array.Empty<LiberaFxUnityRenderAssetBinding>();
        [SerializeField] private LiberaFxUnityMaterialBinding[] autoResolvedMaterials = Array.Empty<LiberaFxUnityMaterialBinding>();
        [SerializeField] private LiberaFxUnityMaterialBinding[] materialOverrides = Array.Empty<LiberaFxUnityMaterialBinding>();
        // #215: the soft Point Set libraries the package reads (the importer fills it from the dependency table by library id).
        [SerializeField] private LazyLoadReference<LiberaFxLibraryAsset>[] softLibraries = Array.Empty<LazyLoadReference<LiberaFxLibraryAsset>>();

        public LazyLoadReference<LiberaFxLibraryAsset>[] SoftLibraries => softLibraries;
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

        public void SetPackageBytes(byte[] bytes)
        {
            packageBytes = bytes;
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
