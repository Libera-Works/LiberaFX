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
    /// Godot's cpu_scene_depth_smoke: the sparks of CollideFixtures.SceneDepth burst from 1.2 m and must stay on the floor y = 0
    /// that the scene depth shows. By default the depth image is injected into the shared world (a camera 10 m above,
    /// looking down, 90 degrees). With LIBERAFX_UNITY_SCENE_DEPTH_CAPTURE=1 it comes from the main camera instead (a
    /// floor box seen from 10 m above; the shared world asks LiberaFxSceneDepth for its small CPU copy), with a step .5 m
    /// high in one quarter of the picture: the sparks there stay on the step, and those in the opposite quarter on the floor.
    /// Then the same without perspective (#627): the camera stands 10 m above (8, 8) with a view 40 m wide, and the step is there in both ways.
    /// Fixtures: CommentImageSmokeTests --scene-depth-fixtures DIR; set LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaCpuSceneDepthVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaCpuSceneDepthVerification
    {
        const string Key = "LiberaCpuSceneDepthVerification.Active";
        const string CaptureKey = "LiberaCpuSceneDepthVerification.Capture";
        static LiberaFxEffect effect;
        static byte[] nodeId;
        static float startTime;
        static bool capture, flat;
        static string perspective;
        const float Step = .5f;
        static double lowest = double.MaxValue, lowestOnStep = double.MaxValue, lowestOpposite = double.MaxValue;
        static uint most;
        static string lowFrames = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, SessionState.GetBool(CaptureKey, false) ? "cpu-scene-depth-capture-verification.txt" : "cpu-scene-depth-verification.txt");

        static LiberaCpuSceneDepthVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run() => Start(false);

        /// <summary>The same with the real camera depth (as LIBERAFX_UNITY_SCENE_DEPTH_CAPTURE=1).</summary>
        public static void RunCapture() => Start(true);

        static void Start(bool withCapture)
        {
            SessionState.SetBool(CaptureKey, withCapture);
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
                // Batch mode: one 1/60 s step a frame, as Unreal and Godot, so that every run plays the same steps.
                Time.captureFramerate = 60;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "cpu-scene-depth.lfxp"));
                nodeId = new NativeSignal(File.ReadAllText(Path.Combine(directory, "cpu-scene-depth.node.txt")).Trim()).Id;
                capture = SessionState.GetBool(CaptureKey, false) || Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SCENE_DEPTH_CAPTURE") == "1";
                var camera = new GameObject("Scene Depth camera").AddComponent<Camera>();
                camera.transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.Euler(90, 0, 0)); // looks down -y
                camera.fieldOfView = 120; // the sparks spread up to about 10 m
                camera.farClipPlane = 100;
                camera.tag = "MainCamera";
                if (capture)
                {
                    var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
                    floor.transform.position = new Vector3(0, -0.005f, 0);
                    floor.transform.localScale = new Vector3(40, 0.01f, 40);
                    var step = GameObject.CreatePrimitive(PrimitiveType.Cube);
                    step.transform.position = new Vector3(10, Step / 2, 10);
                    step.transform.localScale = new Vector3(20, Step, 20);
                }
                else
                {
                    // Libera view axes in Unity coordinates: Right +x, Up +z, Forward -y, at (0, 10, 0).
                    const int size = 64;
                    LiberaFxSharedSimulation.SetSceneDepthForTest(Enumerable.Repeat(10f, size * size).ToArray(), size, size,
                        new double[] { 1, 0, 0, 0, 0, 0, -1, 10, 0, 1, 0, 0, 0, 0, 0, 1 }, 0.5, 0.5); // about 127 degrees: +-20 m
                }
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Sparks");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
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
                        // Only what is on screen collides: a spark that slid out of the view (about +-20 m) may sink.
                        if (effect.InspectCpuParticle(nodeId, index, out var particle) == NativeResult.Ok &&
                            Math.Abs(particle.PositionX) < 15 && Math.Abs(particle.PositionZ) < 15)
                        {
                            if (particle.PositionY < 0.019 && lowFrames.Length < 600)
                                lowFrames += $" [t {Time.time - startTime:F3} dt {Time.deltaTime:F3} id {particle.id} p ({particle.PositionX:F3}, {particle.PositionY:F4}, {particle.PositionZ:F3})]";
                            lowest = Math.Min(lowest, particle.PositionY);
                            // Well inside a quarter: its edges are for the picture's own pixels.
                            if (particle.PositionX > 1.5 && particle.PositionZ > 1.5) lowestOnStep = Math.Min(lowestOnStep, particle.PositionY);
                            if (particle.PositionX < -1.5 && particle.PositionZ < -1.5) lowestOpposite = Math.Min(lowestOpposite, particle.PositionY);
                        }
                }
                if (Time.time < startTime + 2.5f) return; // batchmode frames are short: wait in game time
                EditorApplication.update -= Check;
                var report = $"{most} sparks, lowest y {lowest:F4} ({(capture ? "captured" : "injected")}){lowFrames}, on the step {lowestOnStep:F4}, in the opposite quarter {lowestOpposite:F4}\n";
                Require(most == 160, "The burst played: " + report);
                Require(lowest > (capture ? -0.012 : 0.018), "No spark fell through the floor the scene depth shows: " + report);
                Require(!capture || lowestOnStep > Step - 0.012 && lowestOnStep < Step + .3 && lowestOpposite < .3, "The step is where the camera sees it: " + report);
                if (!flat)
                {
                    WithoutPerspective();
                    perspective = report;
                    return;
                }
                Require(lowestOnStep > Step - 0.012 && lowestOnStep < Step + .3 && lowestOpposite < .3, "Without perspective the step is where the camera sees it: " + report);
                report = perspective + "without perspective: " + report;
                File.WriteAllText(ResultPath, report + "PASS: Unity CPU particles collide with the scene depth" + (capture ? " (camera capture)" : "") + "\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void WithoutPerspective()
        {
            flat = true;
            effect.Stop();
            var camera = Camera.main;
            camera.transform.position = new Vector3(8, 10, 8);
            camera.orthographic = true;
            camera.orthographicSize = 20;
            camera.aspect = 1;
            if (!capture)
            {
                const int size = 64;
                double Along(int texel) => 8 + ((texel + .5) / 32 - 1) * 20; // row 0 is the largest z
                LiberaFxSharedSimulation.SetSceneDepthForTest(Enumerable.Range(0, size * size)
                        .Select(texel => Along(texel % size) > 0 && Along(size - 1 - texel / size) > 0 ? 10 - Step : 10).ToArray(), size, size,
                    new double[] { 1, 0, 0, 8, 0, 0, -1, 10, 0, 1, 0, 8, 0, 0, 0, 1 }, -.05, -.05);
            }
            lowest = lowestOnStep = lowestOpposite = double.MaxValue;
            most = 0;
            lowFrames = "";
            Require(effect.Play() == NativeResult.Ok, "Play without perspective: " + effect.LastError);
            startTime = Time.time;
            EditorApplication.update += Check;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            LiberaFxSharedSimulation.SetSceneDepthForTest(null, 0, 0, null, 0, 0);
            LiberaFxSceneDepth.Release();
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            SessionState.EraseBool(CaptureKey);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
