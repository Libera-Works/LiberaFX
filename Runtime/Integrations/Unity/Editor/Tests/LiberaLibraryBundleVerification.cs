using System;
using System.IO;
using LiberaFx.Unity;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #244 (docs/design/shared-libraries.md §5.3-5.4): soft Point Set library slots in Unity, without a GPU.
    /// Bundle: importing gpu-point-set-library-soft.lfxbundle writes the effect beside it (.lfxp) and its library to the
    /// project's library folder (LiberaFxLibrarySettings), and binds it in the .lfxp import settings; a second bundle of
    /// the same library reuses that file, a newer revision updates it. Swap: a library of the same output from another
    /// library binds; a curve of the same output name is refused with the reason. Unbound: the message names the library.
    /// Scale: 256 effects bound to one library asset; one registration serves them all.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR. Batch, -quit.
    /// </summary>
    public static class LiberaLibraryBundleVerification
    {
        const string Root = "Assets/LiberaBundleVerification";

        public static void Run()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES");
            Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_POINT_SET_FIXTURES.");
            var settings = LiberaFxLibrarySettings.instance;
            var savedFolder = settings.LibraryFolder;
            try
            {
                AssetDatabase.DeleteAsset(Root);
                Directory.CreateDirectory(Root + "/Effects");
                settings.LibraryFolder = Root + "/Core";
                // Import the bundle the way a user drops it in: the postprocessor extracts and binds.
                File.Copy(Path.Combine(directory, "gpu-point-set-library-soft.lfxbundle"), Root + "/Effects/Fire.lfxbundle");
                AssetDatabase.ImportAsset(Root + "/Effects/Fire.lfxbundle", ImportAssetOptions.ForceSynchronousImport);
                var fire = AssetDatabase.LoadAssetAtPath<LiberaFxSpawnableAsset>(Root + "/Effects/Fire.lfxp");
                Require(fire != null, "The effect lands beside the bundle.");
                var slots = LiberaFxPackage.ReadLibrarySlots(fire.PackageBytes);
                Require(slots.Length == 1 && slots[0].ToString().StartsWith("'Shapes' (") && slots[0].Output == "Sphere", "One slot, named: " + slots[0]);
                Require(fire.SoftLibraries.Length == 1 && fire.SoftLibraries[0].isSet, "The bundled library is bound.");
                var library = fire.SoftLibraries[0].asset;
                var libraryPath = AssetDatabase.GetAssetPath(library);
                Require(libraryPath.StartsWith(Root + "/Core/Shapes.Sphere.") && libraryPath.EndsWith(".lfxpts"), "The library is in the library folder: " + libraryPath);
                Require(library.IsRegistered, "The library registers.");
                Require(fire.BindSoftLibraries(fire.PackageBytes, out var error) != null, "The bound effect plays: " + error);
                // A second effect from the same bundle reuses the library file.
                var stamp = File.GetLastWriteTimeUtc(libraryPath);
                File.Copy(Path.Combine(directory, "gpu-point-set-library-soft.lfxbundle"), Root + "/Effects/Smoke.lfxbundle");
                AssetDatabase.ImportAsset(Root + "/Effects/Smoke.lfxbundle", ImportAssetOptions.ForceSynchronousImport);
                var smoke = AssetDatabase.LoadAssetAtPath<LiberaFxSpawnableAsset>(Root + "/Effects/Smoke.lfxp");
                Require(smoke != null && smoke.SoftLibraries[0].asset == library && File.GetLastWriteTimeUtc(libraryPath) == stamp,
                    "The same library file is reused.");
                // A newer revision updates it in place.
                var bundle = File.ReadAllBytes(Path.Combine(directory, "gpu-point-set-library-soft.lfxbundle"));
                var files = LiberaFxPackage.ReadBundle(bundle);
                var at = bundle.Length - files[1].Bytes.Length + 24;
                for (var text = 0; text < 2; ++text) at += 4 + BitConverter.ToInt32(bundle, at);
                at += 4;
                var revision = BitConverter.ToInt64(bundle, at);
                BitConverter.GetBytes(revision + 1).CopyTo(bundle, at);
                File.WriteAllBytes(Root + "/Effects/Spark.lfxbundle", bundle);
                AssetDatabase.ImportAsset(Root + "/Effects/Spark.lfxbundle", ImportAssetOptions.ForceSynchronousImport);
                library = AssetDatabase.LoadAssetAtPath<LiberaFxLibraryAsset>(libraryPath);
                Require(library.LibraryRevision == revision + 1, "A newer revision updates the file.");
                // Swap: another library of the same output; a curve is refused with why.
                File.Copy(Path.Combine(directory, "gpu-point-set-library-small.lfxpts"), Root + "/Core/Small.lfxpts");
                File.Copy(Path.Combine(directory, "gpu-point-set-library-curve.lfxpts"), Root + "/Core/Ring.lfxpts");
                AssetDatabase.ImportAsset(Root + "/Core/Small.lfxpts", ImportAssetOptions.ForceSynchronousImport);
                AssetDatabase.ImportAsset(Root + "/Core/Ring.lfxpts", ImportAssetOptions.ForceSynchronousImport);
                var small = AssetDatabase.LoadAssetAtPath<LiberaFxLibraryAsset>(Root + "/Core/Small.lfxpts");
                var ring = AssetDatabase.LoadAssetAtPath<LiberaFxLibraryAsset>(Root + "/Core/Ring.lfxpts");
                Require(small != null && small.LibraryOutput == "Sphere" && ring != null && ring.PointKind == 2, "The swap libraries import.");
                // A reimport makes a new importer object: fetch it for each change.
                LiberaFxSpawnableImporter Importer() => (LiberaFxSpawnableImporter)AssetImporter.GetAtPath(Root + "/Effects/Smoke.lfxp");
                Require(Importer().SetSoftLibrary(0, small, out error), "A library of the same output binds: " + error);
                smoke = AssetDatabase.LoadAssetAtPath<LiberaFxSpawnableAsset>(Root + "/Effects/Smoke.lfxp");
                var swapped = smoke.BindSoftLibraries(smoke.PackageBytes, out error);
                Require(swapped != null && LiberaFxPackage.ReadInfo(swapped).MissingLibraryCount == 0, "Swapped, it plays: " + error);
                Require(!Importer().SetSoftLibrary(0, ring, out error) && error.Contains("a curve") && error.Contains("'Shapes' ("), "A curve is refused: " + error);
                Require(!Importer().SetSoftLibrary(1, small, out _), "No slot 1.");
                Require(Importer().SetSoftLibrary(0, null, out _), "Unbind.");
                smoke = AssetDatabase.LoadAssetAtPath<LiberaFxSpawnableAsset>(Root + "/Effects/Smoke.lfxp");
                Require(smoke.BindSoftLibraries(smoke.PackageBytes, out error) == null && error.Contains("'Shapes' (") && error.Contains("not bound"),
                    "Unbound is named: " + error);
                // Scale: many effects on one library asset.
                var ready = 0;
                for (var index = 0; index < 256; ++index)
                {
                    var each = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                    each.SetPackageBytes(fire.PackageBytes);
                    each.SetSoftLibraries(new[] { new LazyLoadReference<LiberaFxLibraryAsset>(library) });
                    var bound = each.BindSoftLibraries(each.PackageBytes, out _);
                    if (bound != null && LiberaFxPackage.ReadInfo(bound).MissingLibraryCount == 0) ++ready;
                    UnityEngine.Object.DestroyImmediate(each);
                }
                Require(ready == 256, "Every effect binds the shared library: " + ready);
                Debug.Log("PASS: Unity soft library slots (bundle, swap, scale)");
            }
            finally
            {
                settings.LibraryFolder = savedFolder;
                AssetDatabase.DeleteAsset(Root);
            }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException("LIBERA FX library bundle verification: " + message);
        }
    }
}
