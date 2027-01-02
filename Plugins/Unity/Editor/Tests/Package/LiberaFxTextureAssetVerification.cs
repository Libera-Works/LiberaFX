using System;
using System.IO;
using System.Linq;
using LiberaFx.Unity;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #357 (docs/design/material-export.md, section 9): the textures of an imported effect as assets beside it. First import;
    /// reimport unchanged; the asset moved and renamed; the effect changed; the asset edited; the asset deleted, Make Again and
    /// Forget; the node renamed; two nodes with one name; the .meta locked by version control; an effect that was in the project before; two effects with the same picture; the same effect twice; the setting switched; a replacement. No case makes a
    /// second file or writes over an edited one. The picture that plays is the same with and without the asset.
    /// Fixtures: CommentImageSmokeTests --procedural-fixtures DIR; LIBERAFX_PROCEDURAL_FIXTURES=DIR. Batch, -quit.
    /// </summary>
    public static class LiberaFxTextureAssetVerification
    {
        private const string Root = "Assets/LiberaTextureAssetVerification";
        private const string Effect = Root + "/Fire.lfxp", First = Root + "/Fire" + Name + ".exr", Name = "_Slash_Procedural_Texture";

        public static void Run()
        {
            var fixtures = Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_FIXTURES");
            Require(!string.IsNullOrEmpty(fixtures) && Directory.Exists(fixtures), "Set LIBERAFX_PROCEDURAL_FIXTURES.");
            Require(SystemInfo.supportsComputeShaders, "Needs a graphics device.");
            var original = File.ReadAllBytes(Path.Combine(fixtures, "TextureImport.lfxp"));
            var changed = File.ReadAllBytes(Path.Combine(fixtures, "TextureImportChanged.lfxp"));
            var settings = LiberaFxImportSettings.instance;
            var savedInside = settings.KeepInside;
            try
            {
                LiberaFxTextureAssets.AllowInBatchMode = false;
                settings.KeepInside = false;
                Clear();
                Import(Effect, original);
                Require(Files() == 0 && Bound(Effect) == null, "A build machine makes no asset.");
                LiberaFxTextureAssets.AllowInBatchMode = true;

                FirstImportAndMove(original, changed);
                EditedAndDeleted(original, changed);
                RenamedNode(original, File.ReadAllBytes(Path.Combine(fixtures, "TextureImportRenamed.lfxp")));
                OlderProject(original);
                EqualNames(File.ReadAllBytes(Path.Combine(fixtures, "TextureImportTwo.lfxp")));
                LockedMeta(original, changed);
                TwoEffects(original, changed);
                Settings(original);
                NoIdentity(original);
                WithoutPictures(original);
                Debug.Log("PASS: textures of an effect as assets: first import, reimport, move, change, edit, deletion, two effects, settings, replacement, a device without pictures.");
            }
            finally
            {
                LiberaFxTextureAssets.AllowInBatchMode = false;
                settings.KeepInside = savedInside;
                AssetDatabase.DeleteAsset(Root);
            }
        }

        private static void FirstImportAndMove(byte[] original, byte[] changed)
        {
            Clear();
            Import(Effect, original);
            Require(Files() == 1 && File.Exists(First) && BoundPath(Effect) == First, "The first import makes the texture beside the effect and links it.");
            var importer = (TextureImporter)AssetImporter.GetAtPath(First);
            Require(!importer.sRGBTexture && !importer.mipmapEnabled && Bound(Effect).format == TextureFormat.RGBAHalf, "The file is linear half floats without mip levels.");
            SamePicture(original, First);

            var guid = AssetDatabase.AssetPathToGUID(First);
            var stamp = File.GetLastWriteTimeUtc(First);
            Reimport(Effect);
            Require(Files() == 1 && File.GetLastWriteTimeUtc(First) == stamp && BoundPath(Effect) == First, "A reimport of the same effect writes nothing.");

            // The user files it away under another name, and chooses other import settings.
            AssetDatabase.CreateFolder(Root, "Textures");
            const string moved = Root + "/Textures/MyFlame.exr";
            Require(string.IsNullOrEmpty(AssetDatabase.MoveAsset(First, moved)), "Move the texture.");
            importer = (TextureImporter)AssetImporter.GetAtPath(moved);
            importer.mipmapEnabled = true;
            importer.SaveAndReimport();
            Reimport(Effect);
            Require(Files() == 1 && BoundPath(Effect) == moved, "A moved texture stays linked, and no second one is made.");

            Import(Effect, changed);
            Require(Files() == 1 && BoundPath(Effect) == moved && AssetDatabase.AssetPathToGUID(moved) == guid && File.GetLastWriteTimeUtc(moved) != stamp,
                "A changed effect writes its picture into the same asset.");
            Require(((TextureImporter)AssetImporter.GetAtPath(moved)).mipmapEnabled, "The user's import settings stay.");
            SamePicture(changed, moved);
        }

        private static void EditedAndDeleted(byte[] original, byte[] changed)
        {
            Clear();
            Import(Effect, original);
            var edited = Painted();
            File.WriteAllBytes(First, edited);
            AssetDatabase.ImportAsset(First, ImportAssetOptions.ForceSynchronousImport);
            Reimport(Effect);
            Require(BoundPath(Effect) == First && File.ReadAllBytes(First).SequenceEqual(edited), "An edited picture is used.");
            Import(Effect, changed);
            Require(Files() == 1 && BoundPath(Effect) == First && File.ReadAllBytes(First).SequenceEqual(edited),
                "A changed effect does not write over an edited picture, and the edited one plays.");

            AssetDatabase.DeleteAsset(First);
            Reimport(Effect);
            Require(Files() == 0 && Bound(Effect) == null && Importer(Effect).TextureAssets.Length == 1, "A deleted texture is not made again; the effect plays from inside.");
            LiberaFxTextureAssets.Forget(Effect);
            Import(Effect, original);
            Require(Files() == 0 && Importer(Effect).TextureAssets[0].forgotten, "A forgotten texture stays deleted.");
            LiberaFxTextureAssets.MakeAgain(Effect);
            Require(Files() == 1 && BoundPath(Effect) == First, "Make Again makes it.");
            SamePicture(original, First);

            // The name belongs to a file of the user.
            Clear();
            File.WriteAllBytes(First, edited);
            AssetDatabase.ImportAsset(First, ImportAssetOptions.ForceSynchronousImport);
            Import(Effect, original);
            Require(Files() == 2 && BoundPath(Effect) == Root + "/Fire" + Name + "2.exr" && File.ReadAllBytes(First).SequenceEqual(edited), "A file of the user is never written.");
        }

        private static void RenamedNode(byte[] original, byte[] renamed)
        {
            Clear();
            Import(Effect, original);
            Import(Effect, renamed);
            Require(Files() == 1 && BoundPath(Effect) == First, "A file keeps its name when the node is renamed, and stays linked.");
            Clear();
            Import(Effect, renamed);
            Require(Files() == 1 && BoundPath(Effect) == Root + "/Fire_Flame__A_B_.exr", "A character that a file system refuses becomes _: " + BoundPath(Effect));
        }

        // The second one in the order of the package gets a 2, and both keep their files.
        private static void EqualNames(byte[] two)
        {
            Clear();
            Import(Effect, two);
            string[] Paths() => AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(Effect).Textures
                .Select(texture => texture.texture ? AssetDatabase.GetAssetPath(texture.texture) : null).ToArray();
            var expected = new[] { First, Root + "/Fire" + Name + "2.exr" };
            Require(Files() == 2 && Paths().SequenceEqual(expected), "Two nodes with one name have two files: " + string.Join(", ", Paths()));
            Require(!File.ReadAllBytes(expected[0]).SequenceEqual(File.ReadAllBytes(expected[1])), "Each file has its own picture.");
            var stamps = expected.Select(File.GetLastWriteTimeUtc).ToArray();
            Reimport(Effect);
            Require(Files() == 2 && Paths().SequenceEqual(expected) && expected.Select(File.GetLastWriteTimeUtc).SequenceEqual(stamps),
                "A second import keeps both and writes neither.");
        }

        // Version control that locks files: without its table the effect must not make a file that the next import does not know.
        private static void LockedMeta(byte[] original, byte[] changed)
        {
            const string meta = Effect + ".meta";
            Clear();
            LiberaFxTextureAssets.AllowInBatchMode = false;
            Import(Effect, original);
            LiberaFxTextureAssets.AllowInBatchMode = true;
            File.SetAttributes(meta, File.GetAttributes(meta) | FileAttributes.ReadOnly);
            try
            {
                Reimport(Effect);
                Require(Files() == 0 && Bound(Effect) == null, "A locked .meta: the texture stays inside the effect.");
            }
            finally { File.SetAttributes(meta, File.GetAttributes(meta) & ~FileAttributes.ReadOnly); }
            Reimport(Effect);
            Require(Files() == 1 && BoundPath(Effect) == First, "The .meta checked out: the next import makes the file.");
            File.SetAttributes(meta, File.GetAttributes(meta) | FileAttributes.ReadOnly);
            try
            {
                Import(Effect, changed);
                Require(Files() == 1 && BoundPath(Effect) == First, "A file that is in the table is updated without a change of the .meta.");
                SamePicture(changed, First);
            }
            finally { File.SetAttributes(meta, File.GetAttributes(meta) & ~FileAttributes.ReadOnly); }
        }

        // An effect that an earlier version imported has no table. Unity imports it again after the update, and that makes the
        // files, once: another run makes no second set, not even when the table did not get saved, and no edited file changes.
        private static void OlderProject(byte[] original)
        {
            Clear();
            LiberaFxTextureAssets.AllowInBatchMode = false;
            Import(Effect, original);
            LiberaFxTextureAssets.AllowInBatchMode = true;
            Require(Files() == 0 && Importer(Effect).TextureAssets.Length == 0, "The effect as an earlier version imported it.");
            Reimport(Effect);
            Require(Files() == 1 && BoundPath(Effect) == First, "The import after the update makes the file.");
            var stamp = File.GetLastWriteTimeUtc(First);
            Reimport(Effect);
            Importer(Effect).SetTextureAssets(Array.Empty<LiberaFxTextureRow>());
            Require(Files() == 1 && BoundPath(Effect) == First && File.GetLastWriteTimeUtc(First) == stamp, "A second run makes and writes nothing.");
            var edited = Painted();
            File.WriteAllBytes(First, edited);
            AssetDatabase.ImportAsset(First, ImportAssetOptions.ForceSynchronousImport);
            Reimport(Effect);
            Importer(Effect).SetTextureAssets(Array.Empty<LiberaFxTextureRow>());
            Require(Files() == 1 && BoundPath(Effect) == First && File.ReadAllBytes(First).SequenceEqual(edited), "A second run does not touch an edited file.");
        }

        private static void TwoEffects(byte[] original, byte[] changed)
        {
            // Another effect with the same picture: its own file, so that a change of one leaves the other.
            Clear();
            const string other = Root + "/Smoke.lfxp";
            Import(Effect, original);
            Import(other, WithId(original, Guid.NewGuid()));
            Require(Files() == 2 && BoundPath(other) == Root + "/Smoke" + Name + ".exr" && BoundPath(Effect) == First, "Two effects with the same picture have two files.");

            // The same effect in a second folder: the same content is found and linked.
            Clear();
            AssetDatabase.CreateFolder(Root, "Copy");
            const string copy = Root + "/Copy/Fire.lfxp";
            Import(Effect, original);
            Import(copy, original);
            Require(Files() == 1 && BoundPath(copy) == First, "The same effect twice shares the file.");
            // One changes. The file belongs to the first; the copy, which still has the old picture, gets its own.
            Import(Effect, changed);
            Reimport(copy);
            Require(Files() == 2 && BoundPath(Effect) == First && BoundPath(copy) == Root + "/Copy/Fire" + Name + ".exr", "Each has its own picture.");
            SamePicture(changed, First);
            SamePicture(original, Root + "/Copy/Fire" + Name + ".exr");
        }

        private static void Settings(byte[] original)
        {
            Clear();
            LiberaFxImportSettings.instance.KeepInside = true;
            Import(Effect, original);
            Require(Files() == 0 && Bound(Effect) == null, "The project's setting keeps new textures inside.");
            Importer(Effect).TexturesAndMaterials = LiberaFxAssetPlace.BesideEffect;
            Require(Files() == 1 && BoundPath(Effect) == First, "The effect's own choice wins.");
            Importer(Effect).TexturesAndMaterials = LiberaFxAssetPlace.AsProject;
            Require(Files() == 1 && BoundPath(Effect) == First, "The project's setting does not unlink what was made.");
            LiberaFxImportSettings.instance.KeepInside = false;
            Importer(Effect).TexturesAndMaterials = LiberaFxAssetPlace.InsideEffect;
            Require(Files() == 1 && Bound(Effect) == null && Importer(Effect).TextureAssets.Length == 1, "Inside: the file stays in the project and is not used.");
            Importer(Effect).TexturesAndMaterials = LiberaFxAssetPlace.AsProject;
            Require(Files() == 1 && BoundPath(Effect) == First, "Back again: the same file, no second one.");

            var mine = new Texture2D(4, 4);
            AssetDatabase.CreateAsset(mine, Root + "/Mine.asset");
            Importer(Effect).TextureAssets[0].replacement = mine;
            Importer(Effect).SetTextureAssets(Importer(Effect).TextureAssets);
            Require(Bound(Effect) == mine && AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(Effect).Textures[0].userPicture, "The user's own texture wins.");
        }

        private static void NoIdentity(byte[] original)
        {
            Clear();
            Import(Effect, WithId(original, Guid.Empty));
            Require(Files() == 0 && Bound(Effect) == null, "An effect without an id keeps its textures inside.");
        }

        // #645: a device that cannot make the picture, and no file: the effect plays, its material reads nothing in its place, and the log names the
        // card once. Only an import, which has to make the picture, fails.
        private static void WithoutPictures(byte[] original)
        {
            var told = new System.Collections.Generic.List<string>();
            void Hear(string text, string stack, LogType type) { if (text.Contains("is left out")) told.Add(text); }
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var owner = new GameObject("Without pictures");
            Application.logMessageReceived += Hear;
            LiberaProceduralNative.noPictures = true;
            try
            {
                asset.SetPackageBytes(original);
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                for (var play = 0; play < 2; ++play)
                {
                    Require(effect.Play() == NativeResult.Ok && effect.AdvancePreview(.1) == NativeResult.Ok, "An effect plays without its picture: " + effect.LastError);
                    effect.Stop();
                }
                Require(told.Count == 1 && told[0].StartsWith("LIBERA FX: Without pictures: the Procedural Texture 'Slash Procedural Texture' is left out"),
                    "The log names the card once: " + string.Join(" | ", told));

                using var host = new NativeSpawnableHost(original);
                Require(host.GetRootPayload(SpawnableTemplatePayloadKind.RenderConfiguration, out var render) == NativeResult.Ok, "Render configuration.");
                using var description = LiberaFxProceduralDescription.Read(render);
                var texture = description.resources.Single(item => item.kind == "ProceduralTexture");
                var refused = false;
                try { new LiberaFxProceduralResource(description, texture).Dispose(); }
                catch (NotSupportedException) { refused = true; }
                Require(refused, "An import must not take nothing for the picture.");
                LiberaProceduralNative.LeaveOutPictures(description, "");
                Require(Pixels(texture.file).All(pixel => pixel == Color.clear), "In the place of the picture is black, fully transparent.");
            }
            finally
            {
                LiberaProceduralNative.noPictures = false;
                Application.logMessageReceived -= Hear;
                UnityEngine.Object.DestroyImmediate(owner);
                UnityEngine.Object.DestroyImmediate(asset);
                UnityEngine.Object.DestroyImmediate(bindings);
            }
        }

        // The picture that a scope draws: with the asset, it is the asset; without, the effect's own bake. Both are equal.
        private static void SamePicture(byte[] package, string path)
        {
            using var host = new NativeSpawnableHost(package);
            Require(host.GetRootPayload(SpawnableTemplatePayloadKind.RenderConfiguration, out var render) == NativeResult.Ok, "Render configuration.");
            using var own = LiberaFxProceduralDescription.Read(render);
            using var linked = LiberaFxProceduralDescription.Read(render);
            var asset = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(Effects().Single(effect => BoundPath(effect) == path));
            LiberaFxTextureBinding.Apply(asset.Textures, linked);
            var none = new System.Collections.Generic.Dictionary<string, LiberaFxProceduralResource>();
            LiberaFxProceduralResource Texture(LiberaFxProceduralDescription description) =>
                LiberaFxProceduralResource.Acquire(description, description.resources.Single(item => item.kind == "ProceduralTexture"), none, null);
            using var baked = Texture(own);
            using var file = Texture(linked);
            baked.Update(null, true, null, 0, 0);
            file.Update(null, true, null, 0, 0);
            Require(file.texture == asset.Textures[0].texture && baked.texture != file.texture, "The scope draws with the asset.");
            Require(file.texture.width == baked.texture.width && file.texture.height == baked.texture.height && file.texture.wrapMode == baked.texture.wrapMode &&
                file.texture.filterMode == baked.texture.filterMode, "The asset has the size and sampling of the effect's own texture.");
            Color[] a = Pixels(baked.texture), b = Pixels(file.texture);
            var worst = 0f;
            for (var i = 0; i < a.Length; ++i)
                for (var channel = 0; channel < 4; ++channel) worst = Mathf.Max(worst, Mathf.Abs(a[i][channel] - b[i][channel]));
            Require(a.Length == b.Length && a.Any(pixel => pixel != a[0]) && worst <= 1e-6f, "The asset shows another picture than the effect: the largest difference is " + worst);
        }

        private static Color[] Pixels(Texture texture)
        {
            var request = AsyncGPUReadback.Request(texture, 0, TextureFormat.RGBAFloat);
            request.WaitForCompletion();
            Require(!request.hasError, "Read back " + texture.name);
            return request.GetData<Color>().ToArray();
        }

        private static byte[] Painted()
        {
            var picture = new Texture2D(8, 8, TextureFormat.RGBAHalf, false, true);
            try
            {
                picture.SetPixels(Enumerable.Repeat(new Color(.25f, .5f, 2, 1), 64).ToArray());
                return picture.EncodeToEXR(Texture2D.EXRFlags.None);
            }
            finally { UnityEngine.Object.DestroyImmediate(picture); }
        }

        private static unsafe NativeResult WithId(byte[] package, byte[] identity, byte[] stamped, out ulong size)
        {
            fixed (byte* bytes = package, id = identity, target = stamped)
                return LiberaNative.libera_package_with_asset_id(bytes, (ulong)package.LongLength, id, target,
                    stamped == null ? 0 : (ulong)stamped.LongLength, out size);
        }

        private static byte[] WithId(byte[] package, Guid id)
        {
            var identity = id.ToByteArray();
            Array.Reverse(identity, 0, 4); Array.Reverse(identity, 4, 2); Array.Reverse(identity, 6, 2);
            WithId(package, identity, null, out var count);
            var stamped = new byte[count];
            Require(WithId(package, identity, stamped, out _) == NativeResult.Ok, "Stamp the effect's id.");
            Require(LiberaFxPackage.ReadInfo(stamped).AssetId == id, "The package info gives the id.");
            return stamped;
        }

        private static void Clear()
        {
            AssetDatabase.DeleteAsset(Root);
            Directory.CreateDirectory(Root);
            AssetDatabase.Refresh();
        }

        private static void Import(string path, byte[] bytes)
        {
            File.WriteAllBytes(path, bytes);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
        }

        private static void Reimport(string path) =>
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport | ImportAssetOptions.ForceUpdate);

        private static string[] Effects() =>
            Directory.GetFiles(Root, "*.lfxp", SearchOption.AllDirectories).Select(path => path.Replace('\\', '/')).ToArray();
        private static int Files() => Directory.GetFiles(Root, "*.exr", SearchOption.AllDirectories).Length;
        private static LiberaFxSpawnableImporter Importer(string path) => (LiberaFxSpawnableImporter)AssetImporter.GetAtPath(path);
        private static Texture2D Bound(string path)
        {
            var asset = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(path);
            Require(asset && asset.Textures.Length == 1, path + " has one texture that does not change.");
            return asset.Textures[0].texture;
        }
        private static string BoundPath(string path) => Bound(path) is { } texture && texture ? AssetDatabase.GetAssetPath(texture) : null;

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
