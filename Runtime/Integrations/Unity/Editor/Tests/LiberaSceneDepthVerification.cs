using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Scene Depth (world-layers.md W7c) in Unity, same expectations as Unreal's Libera.Runtime.SceneDepth:
    /// sixteen GPU particles fall from z = 2 along effect -z (the Unity basis keeps effect axes = Unity axes)
    /// and Collide with the depth of the plane z = 0 seen from z = 5, injected through LiberaFxSceneDepth.SetForTest.
    /// Fixtures: CommentImageSmokeTests --scene-depth-fixtures DIR; set LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES=DIR.
    /// With LIBERAFX_UNITY_SCENE_DEPTH_CAPTURE=1 the depth comes from the main camera instead (a thin box at
    /// z = 0 seen from z = 5; LiberaFxSceneDepth captures it automatically, built-in pipeline).
    /// Run LiberaFx.Unity.Editor.LiberaSceneDepthVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaSceneDepthVerification
    {
        const string Key = "LiberaSceneDepthVerification.Active";
        static LiberaFxSpawnableComponent effect;
        static float startTime;
        static bool capture;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "scene-depth-verification.txt");

        static LiberaSceneDepthVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-scene-depth.lfxp"));
                bytes[24] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var node = File.ReadAllText(Path.Combine(directory, "gpu-scene-depth.node.txt")).Trim();
                capture = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SCENE_DEPTH_CAPTURE") == "1";
                var camera = new GameObject("Scene Depth camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                if (capture)
                {
                    camera.transform.SetPositionAndRotation(new Vector3(0, 0, 5), Quaternion.Euler(0, 180, 0)); // looks toward -z
                    var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
                    floor.transform.position = new Vector3(0, 0, -0.005f);
                    floor.transform.localScale = new Vector3(40, 40, 0.01f);
                }
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var material = new Material(Shader.Find("Libera/GPU Particle Billboard")) { enableInstancing = true };
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = node, billboardMaterial = material, spawnRate = 1, sizeScale = 1,
                    textures = new[] { new LiberaGpuTextureBinding { resourceId = "billboardTexture", texture = Texture2D.whiteTexture } } } });
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Falling");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                // The plane z = 0 from (0, 0, 5) looking toward -z: view x = x, y = y, z = 5 - z; 90 degree view (as on Unreal).
                const int size = 64;
                var worldToView = new Matrix4x4(new Vector4(1, 0, 0, 0), new Vector4(0, 1, 0, 0), new Vector4(0, 0, -1, 0), new Vector4(0, 0, 5, 1));
                if (!capture) LiberaFxSceneDepth.SetForTest(Enumerable.Repeat(5f, size * size).ToArray(), size, size, worldToView, 1, 1);
                startTime = Time.time;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            // Batchmode does not render cameras on its own.
            if (capture && Camera.main) Camera.main.Render();
            if (Time.time < startTime + 1.5f) return; // batchmode frames are short: wait in game time
            EditorApplication.update -= Check;
            try
            {
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The effect runs one GPU Particle.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                var alive = particles.Where(p => p.alive != 0).ToArray();
                var report = $"alive {alive.Length}";
                if (alive.Length > 0)
                    report += $", z {alive.Min(p => p.positionAge.z):F4} .. {alive.Max(p => p.positionAge.z):F4}, particle 0 distance {alive[0].color.x:F4} inside {alive[0].color.y} hit {alive[0].color.z}";
                if (capture) report += "; depth: " + LiberaFxSceneDepth.Describe();
                report += "\n";
                Require(alive.Length == 16, "Every particle is alive: " + report);
                Require(alive.Min(p => p.positionAge.z) > 0, "No particle fell through the plane: " + report);
                Require(alive.Max(p => p.positionAge.z) < 1, "The particles fell onto the plane: " + report);
                Require(alive.All(p => Mathf.Abs(p.color.x - p.positionAge.z) < 1e-3f), "Distance is the height above the plane: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity Scene Depth collision matches Unreal" + (capture ? " (camera capture)" : "") + "\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            LiberaFxSceneDepth.Release();
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
