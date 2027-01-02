using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// An effect that comes, goes and comes again: the models and pictures that its plays share are still there when none of them is left, and
    /// go with the effect's asset or with its package. Then what effects that play at one time share
    /// (LiberaFxProceduralCacheVerification). LIBERAFX_RUNTIME_FIXTURES: the folder of the fixtures. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaFxAssetKeepsVerification
    {
        public static void Run()
        {
            Exception failure = null;
            try
            {
                var fixtures = Environment.GetEnvironmentVariable("LIBERAFX_RUNTIME_FIXTURES");
                Verify(fixtures);
                LiberaFxProceduralCacheVerification.Run(Path.Combine(fixtures, "procedural"));
            }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("Asset keeps what is shared FAILED: " + failure);
            else Debug.Log("PASS: what the plays of an effect share stays while its asset is loaded");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        private static List<Object> Made() =>
            Resources.FindObjectsOfTypeAll<Mesh>().Cast<Object>().Concat(Resources.FindObjectsOfTypeAll<RenderTexture>())
                .Where(item => string.IsNullOrEmpty(UnityEditor.AssetDatabase.GetAssetPath(item))).ToList();

        // Unity calls nothing in an asset whose file is imported again. The next effect that is read must find it.
        private static void ImportedAgain(string directory)
        {
            const string path = "Assets/LiberaFxAssetKeeps.lfxp";
            LiberaFxEffectAsset Load(string name)
            {
                File.Copy(Path.Combine(directory, "procedural/" + name + ".lfxp"), path, true);
                UnityEditor.AssetDatabase.ImportAsset(path, UnityEditor.ImportAssetOptions.ForceSynchronousImport | UnityEditor.ImportAssetOptions.ForceUpdate);
                return UnityEditor.AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(path);
            }
            void Play(LiberaFxEffectAsset asset)
            {
                var owner = new GameObject("Asset keeps");
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, null, true) == NativeResult.Ok, "Imported: configuration failed.");
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Imported: it does not play: " + effect.LastError);
                LiberaFxEditModeEffects.Destroy(owner);
            }
            try
            {
                var before = new HashSet<Object>(Made());
                Play(Load("FixedModel"));
                var made = Made().Where(item => !before.Contains(item)).ToList();
                Require(made.Count > 0, "The imported effect has something to keep.");
                Play(Load("EnergyBall"));
                Require(made.All(item => !item), "What an asset kept is gone after its file was imported again.");
            }
            finally { UnityEditor.AssetDatabase.DeleteAsset(path); }
        }

        private static void Verify(string directory)
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var stayed = 0;
            foreach (var name in new[] { "procedural/FixedModel", "procedural/EnergyBall", "procedural/Petals", "procedural/FresnelBall", "vertex-animation" })
            {
                var bytes = File.ReadAllBytes(Path.Combine(directory, name + ".lfxp"));
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                // Starts the effect, draws some frames and takes it away: what it made and is still there, and the milliseconds of its start.
                List<Object> Play(out double milliseconds)
                {
                    var before = new HashSet<Object>(Made());
                    var owner = new GameObject("Asset keeps");
                    owner.SetActive(false);
                    var effect = owner.AddComponent<LiberaFxEffect>();
                    Require(effect.ConfigureForSession(asset, null, true) == NativeResult.Ok, name + ": configuration failed.");
                    owner.SetActive(true);
                    var watch = System.Diagnostics.Stopwatch.StartNew();
                    Require(effect.Play() == NativeResult.Ok, name + " does not play: " + effect.LastError);
                    milliseconds = watch.Elapsed.TotalMilliseconds;
                    for (var frame = 1; frame <= 3; ++frame)
                        Require(effect.AdvancePreview(frame / 30d) == NativeResult.Ok, name + ": advance failed: " + effect.LastError);
                    LiberaFxEditModeEffects.Destroy(owner);
                    return Made().Where(item => !before.Contains(item)).ToList();
                }
                int Left(List<Object> items) => items.Count(item => item);

                var made = Play(out var first);
                var again = Play(out var second);
                stayed += Left(made);
                Debug.Log($"ASSET KEEPS {name}: {Left(made)} models and pictures stay ({string.Join(", ", made.Select(item => item.name))}); the first start {first:F2} ms, the next {second:F2} ms");
                Require(again.Count == 0, $"{name}: the next play made {again.Count} more: " + string.Join(", ", again));
                asset.SetPackageBytes((byte[])bytes.Clone());
                Require(Left(made) == 0, name + ": something stays when the asset gets a package.");
                var last = Play(out _);
                Object.DestroyImmediate(asset);
                Require(Left(last) == 0, name + ": something stays without the asset.");
            }
            Require(stayed >= 5, "The effects have something to keep.");
            ImportedAgain(directory);
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
