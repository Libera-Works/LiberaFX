using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using LiberaFx.Unity;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // The supported package extension and LFXP envelope must agree.
    [ScriptedImporter(5, new[] { "lfxp" })]
    public sealed partial class LiberaFxSpawnableImporter : ScriptedImporter
    {
        [SerializeField] private LiberaFxUnityRenderAssetBinding[] resourceOverrides = Array.Empty<LiberaFxUnityRenderAssetBinding>();
        [SerializeField] private LiberaFxUnityMaterialBinding[] materialOverrides = Array.Empty<LiberaFxUnityMaterialBinding>();
        // #244: the library bound to each soft Point Set library slot (entry i = slot i).
        [SerializeField] private LiberaFxLibraryAsset[] softLibraries = Array.Empty<LiberaFxLibraryAsset>();

        [Serializable]
        private sealed class ImportRenderMaterial
        {
            public string path;
        }

        [Serializable]
        private sealed class ImportRenderNode
        {
            public string kind;
            public string assetPath;
            public string assetIdentity;
            public ImportRenderMaterial[] materials;
        }

        [Serializable]
        private sealed class ImportRenderConfig
        {
            public ImportRenderNode[] nodes;
        }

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
            var seenIdentities = new HashSet<string>(StringComparer.Ordinal);
            var seenMaterials = new HashSet<string>(StringComparer.Ordinal);
            using var host = new NativeSpawnableHost(bytes);
            if (host.GetRootPayload(SpawnableTemplatePayloadKind.RenderConfiguration, out var rootRender) == NativeResult.Ok)
                CollectFromRenderJson(rootRender, context, seenIdentities, seenMaterials, assets, materials);
            if (host.GetTemplateCount(out var templateCount) == NativeResult.Ok)
            {
                for (var i = 0u; i < templateCount; i++)
                {
                    if (host.GetTemplateId(i, out var templateId) == NativeResult.Ok &&
                        host.GetTemplatePayload(templateId, SpawnableTemplatePayloadKind.RenderConfiguration, out var tplRender) == NativeResult.Ok)
                        CollectFromRenderJson(tplRender, context, seenIdentities, seenMaterials, assets, materials);
                }
            }
            resolvedAssets = assets.ToArray();
            resolvedMaterials = materials.ToArray();
        }

        private static void CollectFromRenderJson(byte[] renderBytes, AssetImportContext context,
            HashSet<string> seenIdentities, HashSet<string> seenMaterials,
            List<LiberaFxUnityRenderAssetBinding> assets, List<LiberaFxUnityMaterialBinding> materials)
        {
            if (renderBytes == null || renderBytes.Length == 0) return;
            ImportRenderConfig config = null;
            try { config = JsonUtility.FromJson<ImportRenderConfig>(Encoding.UTF8.GetString(renderBytes)); }
            catch (ArgumentException) { return; }
            if (config?.nodes == null) return;
            foreach (var node in config.nodes)
            {
                if (node == null) continue;
                var identity = !string.IsNullOrEmpty(node.assetPath) ? node.assetPath : node.assetIdentity;
                if (!string.IsNullOrEmpty(identity) &&
                    !identity.StartsWith("builtin:", StringComparison.Ordinal) &&
                    seenIdentities.Add(identity))
                {
                    var obj = LoadEngineObject(identity, context, out _);
                    if (obj != null)
                    {
                        var mesh = obj as Mesh ?? (obj is GameObject go ? go.GetComponentInChildren<MeshFilter>()?.sharedMesh : null);
                        var tex = obj as Texture2D;
                        if (mesh != null || tex != null)
                        {
                            assets.Add(new LiberaFxUnityRenderAssetBinding
                            {
                                assetIdentity = identity,
                                mesh = mesh,
                                texture = tex
                            });
                        }
                    }
                }
                if (node.materials != null)
                {
                    foreach (var matEntry in node.materials)
                    {
                        if (matEntry == null || string.IsNullOrEmpty(matEntry.path) ||
                            matEntry.path.StartsWith("builtin:", StringComparison.Ordinal) ||
                            !seenMaterials.Add(matEntry.path)) continue;
                        var mat = LoadEngineObject(matEntry.path, context, out _) as Material;
                        if (mat != null)
                        {
                            materials.Add(new LiberaFxUnityMaterialBinding
                            {
                                assetIdentity = matEntry.path,
                                material = mat,
                                parameterMappings = Array.Empty<LiberaFxUnityMaterialPropertyBinding>()
                            });
                        }
                    }
                }
            }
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
            foreach (var identity in RendererIdentities(bytes))
            {
                bool Covered(string key) =>
                    LiberaFxEngineAssetIdentity.LoadInEditor(key, out _) != null ||
                    Array.Exists(resourceOverrides ?? Array.Empty<LiberaFxUnityRenderAssetBinding>(), b => b.assetIdentity == key && (b.mesh || b.texture)) ||
                    Array.Exists(materialOverrides ?? Array.Empty<LiberaFxUnityMaterialBinding>(), b => b.assetIdentity == key && b.material);
                if (!Covered(identity) && reported.Add(LiberaFxEffectAsset.MissingText(context.assetPath, identity)))
                    context.LogImportWarning("LIBERA FX: " + LiberaFxEffectAsset.MissingText(context.assetPath, identity));
            }
        }

        // Engine asset identities the package's renderers name (not the built-in ones).
        private static List<string> RendererIdentities(byte[] bytes)
        {
            var identities = new List<string>();
            void Collect(byte[] render)
            {
                if (render == null || render.Length == 0) return;
                ImportRenderConfig config;
                try { config = JsonUtility.FromJson<ImportRenderConfig>(Encoding.UTF8.GetString(render)); }
                catch (ArgumentException) { return; }
                if (config?.nodes == null) return;
                foreach (var node in config.nodes)
                {
                    if (node == null) continue;
                    var identity = !string.IsNullOrEmpty(node.assetPath) ? node.assetPath : node.assetIdentity;
                    if (!string.IsNullOrEmpty(identity) && !identity.StartsWith("builtin:", StringComparison.Ordinal) && !identities.Contains(identity))
                        identities.Add(identity);
                    if (node.materials == null) continue;
                    foreach (var material in node.materials)
                        if (material != null && !string.IsNullOrEmpty(material.path) && !material.path.StartsWith("builtin:", StringComparison.Ordinal) &&
                            !identities.Contains(material.path))
                            identities.Add(material.path);
                }
            }
            using var host = new NativeSpawnableHost(bytes);
            if (host.GetRootPayload(SpawnableTemplatePayloadKind.RenderConfiguration, out var root) == NativeResult.Ok) Collect(root);
            if (host.GetTemplateCount(out var count) == NativeResult.Ok)
                for (var i = 0u; i < count; i++)
                    if (host.GetTemplateId(i, out var id) == NativeResult.Ok &&
                        host.GetTemplatePayload(id, SpawnableTemplatePayloadKind.RenderConfiguration, out var render) == NativeResult.Ok)
                        Collect(render);
            return identities;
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
