using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #175 CPU scene-depth collision in Unity, the same expectations as Unreal's Libera.Runtime.CpuSceneDepth and
    /// Godot's cpu_scene_depth_smoke: the CpuCollideSceneDepth sparks burst from 1.2 m and must stay on the floor y = 0
    /// that the scene depth shows. By default the depth image is injected into the shared world (a camera 10 m above,
    /// looking down, 90 degrees). With LIBERAFX_UNITY_SCENE_DEPTH_CAPTURE=1 it comes from the main camera instead (a
    /// floor box seen from 10 m above; the shared world asks LiberaFxSceneDepth for its small CPU copy).
    /// Fixtures: CommentImageSmokeTests --scene-depth-fixtures DIR; set LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaCpuSceneDepthVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaCpuSceneDepthVerification
    {
        const string Key = "LiberaCpuSceneDepthVerification.Active";
        const string CaptureKey = "LiberaCpuSceneDepthVerification.Capture";
        static LiberaFxSpawnableComponent effect;
        static byte[] nodeId;
        static float startTime;
        static bool capture;
        static double lowest = double.MaxValue;
        static uint most;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "cpu-scene-depth-verification.txt");

        static LiberaCpuSceneDepthVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run() => Start(false);

        /// <summary>The same with the real camera depth (as LIBERAFX_UNITY_SCENE_DEPTH_CAPTURE=1).</summary>
        public static void RunCapture() => Start(true);

        static void Start(bool withCapture)
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            SessionState.SetBool(CaptureKey, withCapture);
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
                var bytes = File.ReadAllBytes(Path.Combine(directory, "cpu-scene-depth.lfxp"));
                nodeId = new NativeSignal(File.ReadAllText(Path.Combine(directory, "cpu-scene-depth.node.txt")).Trim()).Id;
                capture = SessionState.GetBool(CaptureKey, false) || Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SCENE_DEPTH_CAPTURE") == "1";
                var camera = new GameObject("Scene Depth camera").AddComponent<Camera>();
                camera.transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.Euler(90, 0, 0)); // looks down -y
                camera.fieldOfView = 90;
                camera.farClipPlane = 100;
                camera.tag = "MainCamera";
                if (capture)
                {
                    var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
                    floor.transform.position = new Vector3(0, -0.005f, 0);
                    floor.transform.localScale = new Vector3(40, 0.01f, 40);
                }
                else
                {
                    // Libera view axes in Unity coordinates: Right +x, Up +z, Forward -y, at (0, 10, 0).
                    const int size = 64;
                    LiberaFxSharedSimulation.SetSceneDepthForTest(Enumerable.Repeat(10f, size * size).ToArray(), size, size,
                        new double[] { 1, 0, 0, 0, 0, 0, -1, 10, 0, 1, 0, 0, 0, 0, 0, 1 }, 1, 1);
                }
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Sparks");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                    "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startTime = Time.time;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (capture && Camera.main)
                {
                    Camera.main.Render(); // batchmode does not render cameras on its own
                    AsyncGPUReadback.WaitAllRequests();
                }
                if (effect.InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok)
                {
                    most = Math.Max(most, count);
                    for (var index = 0u; index < count; ++index)
                        if (effect.InspectCpuParticle(nodeId, index, out var particle) == NativeResult.Ok)
                            lowest = Math.Min(lowest, particle.PositionY);
                }
                if (Time.time < startTime + 2.5f) return; // batchmode frames are short: wait in game time
                EditorApplication.update -= Check;
                var report = $"{most} sparks, lowest y {lowest:F4} ({(capture ? "captured" : "injected")})\n";
                Require(most == 160, "The burst played: " + report);
                Require(lowest > (capture ? -0.012 : 0.018), "No spark fell through the floor the scene depth shows: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity CPU particles collide with the scene depth" + (capture ? " (camera capture)" : "") + "\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            SessionState.EraseBool(CaptureKey);
            LiberaFxSharedSimulation.SetSceneDepthForTest(null, 0, 0, null, 0, 0);
            LiberaFxSceneDepth.Release();
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
