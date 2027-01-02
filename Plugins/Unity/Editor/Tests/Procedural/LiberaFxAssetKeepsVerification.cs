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
    /// go with the effect's asset or with its package. So does what is read about its draws, with the quad of its sprites.
    /// Then what effects that play at one time share (LiberaFxProceduralCacheVerification).
    /// LIBERAFX_RUNTIME_FIXTURES: the folder of the fixtures. Exits the Editor (0 = pass).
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
            VerifyDraws(Path.Combine(directory, "direct-sprite.lfxp")); // GPU sprites, whose quad waits for the GPU: LiberaGpuEndOfGameVerification
        }

        // The draws of an effect are read once, and its sprites have one quad.
        private static void VerifyDraws(string file)
        {
            var name = Path.GetFileNameWithoutExtension(file);
            var bytes = File.ReadAllBytes(file);
            LiberaFxEffect Start(LiberaFxEffectAsset asset, CoordinateBasis? basis = null)
            {
                var owner = new GameObject("Asset keeps draws");
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                if (basis is { } axes) effect.CoordinateBasis = axes;
                Require(effect.ConfigureForSession(asset, null, true) == NativeResult.Ok, name + ": configuration failed.");
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, name + " does not play: " + effect.LastError);
                Advance(effect, 1);
                return effect;
            }
            void Advance(LiberaFxEffect effect, int frame) =>
                Require(effect.AdvancePreview(frame / 30d) == NativeResult.Ok, name + ": advance failed: " + effect.LastError);
            void End(LiberaFxEffect effect) => LiberaFxEditModeEffects.Destroy(effect.gameObject);
            List<Mesh> Quads() => Resources.FindObjectsOfTypeAll<Mesh>().Where(mesh => mesh.name == "Libera FX sprite quad").ToList();

            var others = Quads().Count;
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var material = new Material(Shader.Find("Hidden/InternalErrorShader"));
            var bound = new LiberaFxUnityMaterialBinding { assetIdentity = "not in the effect", material = material };
            asset.SetResolvedBindings(null, null, null, new[] { bound });
            LiberaFxEffect one = Start(asset), two = Start(asset);
            var draws = asset.DrawsForTest;
            var quad = draws.QuadForTest;
            Require(Quads().Count == others + 1, $"{name}: two plays have one quad, not {Quads().Count - others}.");
            End(one);
            End(two);
            Require(quad, name + ": the quad stays with the asset.");
            End(Start(asset));
            Require(ReferenceEquals(asset.DrawsForTest, draws), name + ": the next play reads nothing again.");

            // What was read of the project is another: by a game in place, by other axes.
            bound.material = new Material(material);
            one = Start(asset);
            Require(!ReferenceEquals(asset.DrawsForTest, draws) && !quad, name + ": another material in a binding is read.");
            draws = asset.DrawsForTest;
            two = Start(asset, CoordinateBasis.Unreal);
            Require(!ReferenceEquals(asset.DrawsForTest, draws), name + ": other axes have their own.");
            End(two);

            // It goes with the package and with the asset; what plays keeps its own.
            quad = draws.QuadForTest;
            asset.SetPackageBytes((byte[])bytes.Clone());
            Require(asset.DrawsForTest == null && Quads().Count == others + 1, name + ": another package, and only what plays has a quad.");
            Advance(one, 2);
            Require(quad, name + ": what plays keeps its quad.");
            End(one);
            Require(!quad, name + ": the quad goes with the last play.");
            End(Start(asset));
            quad = asset.DrawsForTest.QuadForTest;
            Object.DestroyImmediate(asset);
            Require(!quad && Quads().Count == others, name + ": a quad stays without the asset.");
            Object.DestroyImmediate(bound.material);
            Object.DestroyImmediate(material);

            // Imported again.
            var path = "Assets/LiberaAssetKeeps-" + name + ".lfxp";
            try
            {
                File.Copy(file, path, true);
                UnityEditor.AssetDatabase.ImportAsset(path, UnityEditor.ImportAssetOptions.ForceSynchronousImport);
                asset = UnityEditor.AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(path);
                Require(asset, name + " was not imported.");
                End(Start(asset));
                draws = asset.DrawsForTest;
                quad = draws.QuadForTest;
                UnityEditor.AssetDatabase.ImportAsset(path, UnityEditor.ImportAssetOptions.ForceUpdate | UnityEditor.ImportAssetOptions.ForceSynchronousImport);
                Require(!quad, name + ": a quad stays after the import.");
                asset = UnityEditor.AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(path);
                End(Start(asset));
                Require(asset.DrawsForTest != null && !ReferenceEquals(asset.DrawsForTest, draws), name + ": imported again, the draws are read again.");
            }
            finally { UnityEditor.AssetDatabase.DeleteAsset(path); }
            LiberaFxEffectAsset.LetGoOfUnloaded(int.MaxValue); // Unity tells a deleted asset nothing: the next effect that reads its package asks, or a frame of the game
            Require(Quads().Count == others, $"{name}: {Quads().Count - others} quads stay without the file.");
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
