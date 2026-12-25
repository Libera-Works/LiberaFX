using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #180 Effect node (docs/design/effect-node.md). effect-node.lfxp (LIBERAFX_EFFECT_NODE_FIXTURES, written by
    /// --effect-node-fixtures) spawns two Effect nodes of one sample effect at x = -1.5 and x = +1.5 from On Start; the
    /// package stores their template body once (header flag 8). Checks that both spawn as their own instances, draw on
    /// their own sides of the camera, and end by themselves (a Stop notice each), after which the effect ends and
    /// releases its draws. Then scope-life.lfxp (#369): the game hears the Signals of groups that begin and end in the steps
    /// that scope-life.txt says. Then warmup.lfxp and warmup-none.lfxp (#419): an effect with an Effect Warmup of 210
    /// steps has as many particles as the same one without it has 210 steps later. Then host-point-sets.lfxp (#534): the births follow places that
    /// the Effect Graph reads from Point Sets, step by step as host-point-sets.txt says. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaEffectNodeVerification
    {
        public static async void Run()
        {
            Exception failure = null;
            try
            {
                await Verify();
                ScopeLife();
                var without = ParticleCounts("warmup-none", 286);
                var warmed = ParticleCounts("warmup", 76);
                Require(without.Max() > 0 && warmed.SequenceEqual(without.Skip(210)),
                    $"With a Warmup: {string.Join(", ", warmed)}, without it 210 steps later: {string.Join(", ", without.Skip(210))}.");
                var expected = File.ReadAllText(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_FIXTURES"), "host-point-sets.txt"))
                    .Split(' ').Select(long.Parse).ToList();
                var born = ParticleCounts("host-point-sets", 40);
                Require(expected.Count == 40 && born.SequenceEqual(expected),
                    $"Births by the Point Sets of the Effect Graph: {string.Join(", ", born)}, expected {string.Join(", ", expected)}.");
            }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("Effect node FAILED: " + failure);
            else Debug.Log("PASS: Unity Effect node: shared body, two instances, drawing and natural end");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static async Task Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_EFFECT_NODE_FIXTURES.");
            var output = Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_OUTPUT");
            var bytes = File.ReadAllBytes(Path.Combine(directory, "effect-node.lfxp"));
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var cameraObject = new GameObject("Effect node camera");
            var camera = cameraObject.AddComponent<Camera>();
            camera.transform.position = new Vector3(0, 0, -10);
            camera.orthographic = true;
            camera.orthographicSize = 2;
            camera.nearClipPlane = .1f;
            camera.farClipPlane = 50;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.cullingMask = 1 << 8;
            var target = new RenderTexture(256, 128, 16, RenderTextureFormat.ARGB32);
            target.Create();
            camera.targetTexture = target;
            var pixels = new Texture2D(256, 128, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            // Imported like a project asset (the importer prepares its procedural resources), as in
            // LiberaProceduralVerification.
            const string assetPath = "Assets/LiberaEffectNodeVerification.lfxp";
            File.WriteAllBytes(assetPath, bytes);
            AssetDatabase.ImportAsset(assetPath, ImportAssetOptions.ForceSynchronousImport);
            var asset = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(assetPath);
            Require(asset, "effect-node.lfxp did not import.");
            var owner = new GameObject("Effect node owner") { layer = 8 };
            owner.SetActive(false);
            try
            {
                var component = owner.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, "configuration failed.");
                component.SkipUnseenDraws = false;
                owner.SetActive(true);
                var spawned = new HashSet<string>();
                var ended = new HashSet<string>();
                component.HostEventReceived += item =>
                {
                    var key = BitConverter.ToString(item.ContainerId) + "/" + item.InstanceId;
                    if (item.EventKind == SpawnableHostEventKind.Spawn) spawned.Add(key);
                    else if (item.EventKind is SpawnableHostEventKind.Stop or SpawnableHostEventKind.Destroy) ended.Add(key);
                };
                Require(component.Play() == NativeResult.Ok, "effect-node.lfxp does not play: " + component.LastError);
                var time = 0d;
                for (var frame = 1; frame <= 6; ++frame)
                    Require(component.AdvancePreview(time = frame / 60d) == NativeResult.Ok, "advance failed: " + component.LastError);
                var statistics = component.Statistics;
                Debug.Log($"EFFECT NODE spawned {spawned.Count} ({string.Join(", ", spawned)}), CPU particles {statistics.CpuParticles}, " +
                    $"render scopes {component.ActiveRenderScopeCount}");
                Require(spawned.Count == 2 && spawned.Select(key => key.Split('/')[0]).Distinct().Count() == 2,
                    "Both Effect nodes must spawn their own instance.");
                Require(statistics.CpuParticles > 0, "The instances must run their particles.");
                // Procedural textures and models are generated on an editor frame, like LiberaProceduralVerification.
                await NextFrame();
                var (left, right) = Capture(camera, target, pixels);
                if (!string.IsNullOrEmpty(output) && Path.IsPathRooted(output))
                    File.WriteAllBytes(Path.Combine(output, "unity-effect-node.png"), pixels.EncodeToPNG());
                Debug.Log($"EFFECT NODE pixels left {left}, right {right}");
                Require(left > 0 && right > 0, "Each instance must draw on its own side.");
                for (var frame = 7; frame <= 600 && component.State != LiberaFxEffectState.Finished; ++frame)
                    Require(component.AdvancePreview(time = frame / 60d) == NativeResult.Ok, "advance failed: " + component.LastError);
                Debug.Log($"EFFECT NODE ended {ended.Count} by {time:0.00} s, root finished {component.State == LiberaFxEffectState.Finished}");
                Require(ended.Count == 2 && spawned.SetEquals(ended), "Both instances must end by themselves.");
                Require(component.State == LiberaFxEffectState.Finished, "The effect must end after its Effect nodes.");
                Require(component.ActiveRenderScopeCount == 0 && component.RenderStatistics.activeSubmissions == 0,
                    "The ended effect must release its draws.");
                await NextFrame();
                var (afterLeft, afterRight) = Capture(camera, target, pixels);
                Require(afterLeft + afterRight == 0, "Nothing may be drawn after the end.");
                Require(component.Stop() == NativeResult.Ok, "Stop failed.");
            }
            finally
            {
                RenderTexture.active = previous;
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(cameraObject);
                target.Release();
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(pixels);
                AssetDatabase.DeleteAsset(assetPath);
            }
        }

        static void ScopeLife()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_FIXTURES");
            var script = File.ReadAllLines(Path.Combine(directory, "scope-life.txt")).Select(line => line.Trim().Split(' '))
                .Where(words => words.Length == 3).Select(words => (Fire: words[0] == "fire", Step: int.Parse(words[1]), Name: words[2])).ToArray();
            Require(script.Any(item => item.Fire) && script.Any(item => !item.Fire), "scope-life.txt is read.");
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "scope-life.lfxp")));
            var owner = new GameObject("Scope life");
            owner.SetActive(false);
            try
            {
                var component = owner.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, "scope-life configuration failed.");
                var heard = new List<string>();
                component.SignalReceived += item => { if (item.InstanceId == 0) heard.Add(item.Name); };
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, "scope-life.lfxp does not play: " + component.LastError);
                for (var step = 0; step <= 90; ++step)
                {
                    foreach (var item in script.Where(item => item.Fire && item.Step == step))
                        Require(component.SendSignal(item.Name) == NativeResult.Ok, $"The game sends {item.Name}: {component.LastError}");
                    Require(component.AdvancePreview(step / 60d) == NativeResult.Ok, $"Step {step} of scope-life: {component.LastError}");
                    var expected = script.Where(item => !item.Fire && item.Step == step).Select(item => item.Name).OrderBy(name => name, StringComparer.Ordinal);
                    Require(heard.OrderBy(name => name, StringComparer.Ordinal).SequenceEqual(expected),
                        $"Step {step}: heard {string.Join(", ", heard)}, expected {string.Join(", ", expected)}.");
                    heard.Clear();
                }
                Require(component.State != LiberaFxEffectState.Finished, "With End automatically when idle off the effect waits.");
                Require(component.Stop() == NativeResult.Ok, "Stop failed.");
            }
            finally
            {
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(asset);
            }
        }

        static List<long> ParticleCounts(string package, int steps)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_FIXTURES"), package + ".lfxp")));
            var owner = new GameObject(package);
            owner.SetActive(false);
            try
            {
                var component = owner.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, package + " configuration failed.");
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, $"{package}.lfxp does not play: {component.LastError}");
                var counts = new List<long>();
                for (var step = 0; step < steps; ++step)
                {
                    Require(component.AdvancePreview(step / 60d) == NativeResult.Ok, $"Step {step} of {package}: {component.LastError}");
                    counts.Add((long)component.Statistics.CpuParticles);
                }
                Require(component.Stop() == NativeResult.Ok, "Stop failed.");
                return counts;
            }
            finally
            {
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(asset);
            }
        }

        static Task NextFrame()
        {
            var completion = new TaskCompletionSource<bool>();
            EditorApplication.CallbackFunction tick = null;
            tick = () =>
            {
                EditorApplication.update -= tick;
                completion.TrySetResult(true);
            };
            EditorApplication.update += tick;
            EditorApplication.QueuePlayerLoopUpdate();
            return completion.Task;
        }

        static (int Left, int Right) Capture(Camera camera, RenderTexture target, Texture2D pixels)
        {
            camera.Render();
            RenderTexture.active = target;
            pixels.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
            pixels.Apply();
            LiberaTestCapture.Save(pixels, "pixels");
            RenderTexture.active = null;
            var colors = pixels.GetPixels32();
            int left = 0, right = 0;
            for (var index = 0; index < colors.Length; ++index)
            {
                var pixel = colors[index];
                if (pixel.r <= 25 && pixel.g <= 25 && pixel.b <= 25) continue;
                if (index % target.width < target.width / 2) ++left;
                else ++right;
            }
            return (left, right);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
