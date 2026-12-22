using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using LiberaFx.Unity;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #357 (docs/design/material-export.md, section 9): the textures of an imported effect as assets beside it. Only a
    /// Procedural Texture that does not change can be a file; the others stay inside the effect.
    /// A reimport never makes an asset twice and never writes over what the user changed: the table in the .meta of the .lfxp
    /// (LiberaFxTextureRow) says which asset is which texture, and the asset itself what it was made from (<see cref="Made"/>).
    /// </summary>
    public sealed class LiberaFxTextureAssets : AssetPostprocessor
    {
        private const string Label = "LiberaFxTexture-";

        /// <summary>What LIBERA FX knows of an asset that it made: the userData of its importer, so it stays with the asset.</summary>
        [Serializable]
        internal sealed class Made
        {
            public string id = "";
            /// <summary>The effect's texture that it was made from (LiberaFxTextureBinding.content).</summary>
            public string content = "";
            /// <summary>Hash of the file as it was written: another hash means that the user edited it.</summary>
            public string file = "";
            /// <summary>GUID of the .lfxp that made it: only that one writes it.</summary>
            public string owner = "";

            internal static Made Of(string path)
            {
                var data = AssetImporter.GetAtPath(path)?.userData;
                if (string.IsNullOrEmpty(data) || data[0] != '{') return null;
                try { return JsonUtility.FromJson<Made>(data) is { } made && made.id != "" ? made : null; }
                catch (ArgumentException) { return null; }
            }
        }

        /// <summary>A build machine commits nothing, so its imports make nothing. Tests set this.</summary>
        internal static bool AllowInBatchMode;

        internal static string Id(Guid effect, string nodeId) =>
            effect == Guid.Empty ? "" : effect.ToString("N") + "-" + nodeId.Replace("-", "").ToLowerInvariant();

        internal static string Existing(string guid)
        {
            var path = string.IsNullOrEmpty(guid) ? "" : AssetDatabase.GUIDToAssetPath(guid);
            return path != "" && File.Exists(path) ? path : null;
        }

        internal static bool IsGone(LiberaFxTextureRow row) => row.guid != "" && !row.replacement && Existing(row.guid) == null;

        // An asset without its record is the user's own.
        internal static bool IsEdited(string path, Made made) => made == null || FileHash(path) != made.file;

        private static string FileHash(string path) => LiberaFxProceduralDefinition.Hash(File.ReadAllBytes(path));

        // Every scope of the package.
        private static IEnumerable<byte[]> RenderConfigurations(byte[] package)
        {
            using var host = new NativeSpawnableHost(package);
            if (host.GetRootPayload(SpawnableTemplatePayloadKind.RenderConfiguration, out var root) == NativeResult.Ok) yield return root;
            if (host.GetTemplateCount(out var count) != NativeResult.Ok) yield break;
            for (var i = 0u; i < count; ++i)
                if (host.GetTemplateId(i, out var id) == NativeResult.Ok &&
                    host.GetTemplatePayload(id, SpawnableTemplatePayloadKind.RenderConfiguration, out var render) == NativeResult.Ok)
                    yield return render;
        }

        // Calls visit for each constant texture until it answers true.
        private static void Visit(byte[] package, Func<LiberaFxProceduralDescription, LiberaFxProceduralDefinition, bool> visit)
        {
            foreach (var render in RenderConfigurations(package))
            {
                using var description = LiberaFxProceduralDescription.Read(render);
                foreach (var definition in description?.resources ?? Array.Empty<LiberaFxProceduralDefinition>())
                    if (definition.kind == "ProceduralTexture" && definition.identity != null && visit(description, definition)) return;
            }
        }

        /// <summary>The effect's textures that do not change, once each, without an asset.</summary>
        internal static LiberaFxTextureBinding[] ConstantTextures(byte[] package)
        {
            var textures = new List<LiberaFxTextureBinding>();
            Visit(package, (_, definition) =>
            {
                if (!textures.Exists(item => item.nodeId == definition.nodeId))
                    textures.Add(new LiberaFxTextureBinding { nodeId = definition.nodeId, content = definition.Content });
                return false;
            });
            return textures.ToArray();
        }

        private static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            if (AssetDatabase.IsAssetImportWorkerProcess()) return;
            foreach (var path in imported)
                if (path.EndsWith(".lfxp", StringComparison.OrdinalIgnoreCase)) Update(path);
        }

        /// <summary>Makes what the effect's textures need and brings the table up to date. Nothing to do: nothing is written.</summary>
        private static void Update(string effectPath)
        {
            var asset = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(effectPath);
            if (!asset || !(AssetImporter.GetAtPath(effectPath) is LiberaFxSpawnableImporter importer)) return;
            if (asset.Textures.Length == 0 && importer.TextureAssets.Length == 0) return;
            var effect = LiberaFxPackage.ReadInfo(asset.PackageBytes).AssetId;
            var rows = importer.TextureAssets.ToList();
            var inside = importer.TexturesAndMaterials == LiberaFxAssetPlace.InsideEffect ||
                importer.TexturesAndMaterials == LiberaFxAssetPlace.AsProject && LiberaFxImportSettings.instance.KeepInside;
            var without = asset.Textures.Count(texture => !rows.Exists(row => row.id == Id(effect, texture.nodeId)));
            if (Obstacle(effectPath, effect) is { } obstacle)
            {
                if (without != 0 && !inside) Debug.Log($"LIBERA FX: {effectPath}: {without} texture(s) stay inside the effect: {obstacle}.");
                return;
            }

            // A texture that left the effect: its row goes, its asset stays. A replacement is the user's and stays too.
            var changed = rows.RemoveAll(row =>
            {
                if (row.replacement || asset.Textures.Any(texture => Id(effect, texture.nodeId) == row.id)) return false;
                if (Existing(row.guid) is { } kept) Debug.Log($"LIBERA FX: {effectPath} has no use for {kept} any more. The file stays.");
                return true;
            }) != 0;
            var me = AssetDatabase.AssetPathToGUID(effectPath);
            var rewritten = false;
            var locked = 0;
            foreach (var texture in asset.Textures)
            {
                var id = Id(effect, texture.nodeId);
                var row = rows.Find(item => item.id == id);
                if (row != null)
                {
                    if (row.replacement || importer.TexturesAndMaterials == LiberaFxAssetPlace.InsideEffect) continue;
                    // Gone: never made again by itself. The user deleted it, or a colleague did not commit it.
                    if (!(Existing(row.guid) is { } path)) continue;
                    var made = Made.Of(path);
                    if (IsEdited(path, made))
                    {
                        if (made != null && made.content != texture.content)
                            Debug.Log($"LIBERA FX: {effectPath} has a new picture for {path}, which you edited. Yours stays; delete the file and use Make Again for the new one.");
                        continue;
                    }
                    if (made.content == texture.content) continue;
                    if (made.owner == me || Existing(made.owner) == null)
                    {
                        rewritten |= Write(asset, texture, id, me, path);
                        continue;
                    }
                    // Another effect made it and shows the old picture: this one gets its own.
                }
                else if (inside) continue;
                // Without a row the next import would not know the file.
                if (!CanKeepTable(effectPath))
                {
                    ++locked;
                    continue;
                }
                var found = Search(id, texture.content);
                if (found.Count > 1)
                {
                    Debug.LogWarning($"LIBERA FX: {effectPath}: a texture stays inside the effect, because several files were made from it: {string.Join(", ", found)}. Keep one, or set it as the replacement.");
                    continue;
                }
                var target = found.Count == 1 ? found[0] : NewPath(effectPath, AssetName(asset.PackageBytes, texture.nodeId));
                if (found.Count == 0 && !Write(asset, texture, id, me, target)) continue;
                if (row == null) rows.Add(row = new LiberaFxTextureRow { id = id });
                row.guid = AssetDatabase.AssetPathToGUID(target);
                row.forgotten = false;
                changed = true;
            }
            if (locked != 0) Debug.Log($"LIBERA FX: {effectPath}: {locked} texture(s) stay inside the effect: its .meta file is locked, and the table of its textures is in there. Check it out and import the effect again.");
            if (changed && CanKeepTable(effectPath)) importer.SetTextureAssets(rows);
            else if (rewritten) AssetDatabase.ImportAsset(effectPath, ImportAssetOptions.ForceUpdate);
        }

        // Asks version control for the .meta of the .lfxp, which holds the table.
        private static bool CanKeepTable(string effectPath) => CanWrite(effectPath + ".meta");

        private static bool CanWrite(string path) =>
            AssetDatabase.MakeEditable(path) && (!File.Exists(path) || (File.GetAttributes(path) & FileAttributes.ReadOnly) == 0);

        private static LiberaFxSpawnableImporter Editable(string effectPath)
        {
            if (!(AssetImporter.GetAtPath(effectPath) is LiberaFxSpawnableImporter importer)) return null;
            if (CanKeepTable(effectPath)) return importer;
            Debug.LogWarning($"LIBERA FX: the .meta file of {effectPath} is locked. Check it out first.");
            return null;
        }

        // Why nothing can be made for this effect here, or null.
        private static string Obstacle(string effectPath, Guid effect) =>
            effect == Guid.Empty ? "its project was never saved, so it has no id. Save it and export it again"
            : !effectPath.StartsWith("Assets/", StringComparison.Ordinal) ? "its folder is not in Assets"
            : Application.isBatchMode && !AllowInBatchMode ? "this is a batch mode import, and nobody would commit the files"
            : SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null || !SystemInfo.supportsComputeShaders ? "there is no graphics device to draw them"
            : null;

        // The files made for this id from the same content, by their label (an index of Unity). Only asked before a new one is made.
        private static List<string> Search(string id, string content) =>
            AssetDatabase.FindAssets("l:" + Label + id).Select(AssetDatabase.GUIDToAssetPath)
                .Where(path => Made.Of(path) is { } made && made.id == id && made.content == content).Distinct().ToList();

        // The name of the texture's node as Core writes it for a file (libera_render_description_procedural_asset_name).
        private static string AssetName(byte[] package, string nodeId)
        {
            var name = "";
            Visit(package, (description, definition) =>
            {
                if (definition.nodeId != nodeId) return false;
                name = description.AssetName(definition);
                return true;
            });
            return name;
        }

        // The name of a new file. Only its first name: the table knows the file by its GUID, so a node that is renamed later
        // keeps its file. Equal names get 2, 3 ... in the order of the package.
        private static string NewPath(string effectPath, string textureName)
        {
            var name = Path.GetDirectoryName(effectPath)!.Replace('\\', '/') + "/" + Path.GetFileNameWithoutExtension(effectPath) + "_" + textureName;
            var path = name + ".exr";
            for (var number = 2; File.Exists(path) || AssetDatabase.AssetPathToGUID(path, AssetPathToGUIDOptions.OnlyExistingAssets) != ""; ++number)
                path = name + number + ".exr";
            return path;
        }

        // Writes the effect's picture. The import settings are set for a new file only: later they are the user's.
        private static bool Write(LiberaFxEffectAsset asset, LiberaFxTextureBinding texture, string id, string owner, string path)
        {
            var isNew = !File.Exists(path);
            // Its .meta holds the hash of what is written here: without it the next import would take the file for an edited one.
            if (!isNew && !(CanWrite(path) && CanWrite(path + ".meta")))
            {
                Debug.LogWarning($"LIBERA FX: {path} or its .meta is locked, so it keeps the old picture. The effect plays with the new one inside it. Check both out and import the effect again.");
                return false;
            }
            byte[] bytes;
            try
            {
                bytes = Bake(asset.PackageBytes, texture);
                File.WriteAllBytes(path, bytes);
            }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException || error is InvalidOperationException || error is NotSupportedException)
            {
                Debug.LogWarning($"LIBERA FX: cannot write {path}: {error.Message} The effect plays with the picture inside it.");
                return false;
            }
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            var importer = (TextureImporter)AssetImporter.GetAtPath(path);
            if (isNew)
            {
                // The same picture as the effect's own: linear half floats, bilinear, repeated, no mip levels.
                importer.textureType = TextureImporterType.Default;
                importer.sRGBTexture = false;
                importer.alphaSource = TextureImporterAlphaSource.FromInput;
                importer.alphaIsTransparency = false;
                importer.npotScale = TextureImporterNPOTScale.None;
                importer.mipmapEnabled = false;
                importer.wrapMode = TextureWrapMode.Repeat;
                importer.filterMode = FilterMode.Bilinear;
                var platform = importer.GetDefaultPlatformTextureSettings();
                platform.maxTextureSize = 8192;
                platform.format = TextureImporterFormat.RGBAHalf;
                platform.textureCompression = TextureImporterCompression.Uncompressed;
                importer.SetPlatformTextureSettings(platform);
            }
            importer.userData = JsonUtility.ToJson(new Made { id = id, content = texture.content, file = LiberaFxProceduralDefinition.Hash(bytes), owner = owner });
            importer.SaveAndReimport();
            if (isNew) AssetDatabase.SetLabels(AssetDatabase.LoadMainAssetAtPath(path), new[] { Label + id });
            Debug.Log($"LIBERA FX: {(isNew ? "made" : "updated")} {path}.");
            return true;
        }

        // The picture as the effect draws it, as an EXR file of half floats.
        private static byte[] Bake(byte[] package, LiberaFxTextureBinding texture)
        {
            byte[] file = null;
            Visit(package, (description, definition) =>
            {
                if (definition.nodeId != texture.nodeId || definition.Content != texture.content) return false;
                using var resource = new LiberaFxProceduralResource(description, definition);
                resource.Update(null, true, null, 0, 0);
                var previous = RenderTexture.active;
                var read = new Texture2D(resource.texture.width, resource.texture.height, TextureFormat.RGBAHalf, false, true);
                try
                {
                    RenderTexture.active = (RenderTexture)resource.texture;
                    read.ReadPixels(new Rect(0, 0, read.width, read.height), 0, 0, false);
                    file = read.EncodeToEXR(Texture2D.EXRFlags.None);
                }
                finally { RenderTexture.active = previous; UnityEngine.Object.DestroyImmediate(read); }
                return true;
            });
            return file ?? throw new InvalidOperationException("The effect has no such texture.");
        }

        /// <summary>Forgets that the missing assets of an effect were made, so that the import makes them again.</summary>
        public static void MakeAgain(string effectPath)
        {
            if (!(Editable(effectPath) is { } importer)) return;
            importer.SetTextureAssets(importer.TextureAssets.Where(row => !IsGone(row)));
        }

        /// <summary>Leaves the missing assets of an effect missing, without a warning at each import.</summary>
        public static void Forget(string effectPath)
        {
            if (!(Editable(effectPath) is { } importer)) return;
            foreach (var row in importer.TextureAssets) if (IsGone(row)) row.forgotten = true;
            importer.SetTextureAssets(importer.TextureAssets);
        }
    }
}
