using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Scene Depth (world-layers.md W7c) in Unity: the depth that LiberaFxSceneDepth captures by itself from the effects' camera, in the
    /// built-in pipeline (RunCapture) and URP (RunUrp). Particles that meet a depth given by the test are Tests/Engines/scene_depth.py.
    /// Fixtures: CommentImageSmokeTests --scene-depth-fixtures DIR; set LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES=DIR.
    /// The camera sees a floor at z = 0 from z = 5, with a step .5 m high in one quarter of the picture. Of two effects with sixteen
    /// falling GPU particles each, one falls onto the step and one onto the floor in the opposite quarter, so a picture read upside
    /// down or mirrored fails.
    /// Then the picture is looked up at both places for each rendering path and target, and the capture ends with its readers.
    /// Run them in a dedicated project (no -quit); they exit the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaSceneDepthVerification
    {
        const string Key = "LiberaSceneDepthVerification.Active";
        const string ModeKey = "LiberaSceneDepthVerification.Mode";
        const float Step = .5f;
        // The effect and the height that its particles meet.
        static readonly List<(LiberaFxEffect Effect, float Ground)> effects = new List<(LiberaFxEffect, float)>();
        static RenderPipelineAsset previousPipeline;
        static float startTime;
        static int startFrame;
        static string passed;
        static bool chosen;
        static Camera first, shown;
        static int change;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "scene-depth-verification.txt");

        static LiberaSceneDepthVerification() => EditorApplication.playModeStateChanged += Changed;

        /// <summary>The depth of the main camera, in the built-in pipeline.</summary>
        public static void RunCapture() => Start("built-in");

        /// <summary>The depth of the main camera, in URP with its Depth Texture on.</summary>
        public static void RunUrp() => Start("URP");

        static void Start(string pipeline)
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            if (pipeline == "URP" && LiberaVisualScene.CreateUrp(out var note) == null)
            {
                File.WriteAllText(ResultPath, "FAIL: " + note + "\n");
                LiberaVerification.End(1);
                return;
            }
            SessionState.SetString(ModeKey, pipeline);
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                // Collide looks once in a step. A frame of 50 ms and more, as on a busy machine, takes a particle past the ground and its Thickness.
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES.");
                var pipeline = SessionState.GetString(ModeKey, "");
                Time.captureDeltaTime = 1f / 60;
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-scene-depth-placed.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var node = File.ReadAllText(Path.Combine(directory, "gpu-scene-depth.node.txt")).Trim();
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                if (pipeline == "URP") LiberaVisualScene.UsePipeline(LiberaVisualScene.SavedUrp());
                Require((GraphicsSettings.currentRenderPipeline != null) == (pipeline == "URP"), "The pipeline in use is " + pipeline + ".");
                var camera = new GameObject("Scene Depth camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.transform.SetPositionAndRotation(new Vector3(0, 0, 5), Quaternion.Euler(0, 180, 0)); // looks toward -z
                Box(new Vector3(0, 0, -0.005f), new Vector3(40, 40, 0.01f));
                Box(new Vector3(5, 5, Step / 2), new Vector3(10, 10, Step));
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = node, spawnRate = 1, sizeScale = 1 } });
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                effects.Clear();
                foreach (var (place, ground) in new[] { (new Vector3(1, 1, 0), Step), (new Vector3(-1, -1, 0), 0f) })
                {
                    var owner = new GameObject("Falling");
                    owner.transform.position = place;
                    owner.SetActive(false);
                    var effect = owner.AddComponent<LiberaFxEffect>();
                    effects.Add((effect, ground));
                    Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                    owner.SetActive(true);
                    Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                }
                startTime = Time.time;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Box(Vector3 centre, Vector3 size)
        {
            var box = GameObject.CreatePrimitive(PrimitiveType.Cube);
            box.transform.position = centre;
            box.transform.localScale = size;
            // A primitive's own material is the built-in pipeline's; URP would not draw it into the depth.
            if (GraphicsSettings.currentRenderPipeline != null) box.GetComponent<MeshRenderer>().sharedMaterial = new Material(Shader.Find("Universal Render Pipeline/Lit"));
        }

        static void Check()
        {
            // Batchmode does not render cameras on its own.
            if (Camera.main) Camera.main.Render();
            if (Time.time < startTime + 1.5f) return;
            EditorApplication.update -= Check;
            try
            {
                var report = "depth: " + LiberaFxSceneDepth.Describe() + "\n";
                foreach (var (effect, ground) in effects) report += Fallen(effect, ground, report);
                report += GraphicsSettings.currentRenderPipeline == null ? BuiltInWays() : UrpWays();
                passed = report;
                first = Camera.main;
                first.enabled = false;
                var second = new GameObject("Second camera").AddComponent<Camera>();
                second.transform.SetPositionAndRotation(first.transform.position, first.transform.rotation);
                second.tag = "MainCamera";
                shown = second;
                change = 0;
                startFrame = Time.frameCount;
                EditorApplication.update += CheckChange;
            }
            catch (Exception error) { Finish(error); }
        }

        // The game shows another camera while the effects read: the depth comes from that one. The depth is the one of the effects'
        // camera (#566): then a camera without the MainCamera tag, one that draws into a texture, and Effect Camera Override of a camera
        // that is off, beside the one before.
        static void CheckChange()
        {
            shown.Render();
            if (Time.frameCount < startFrame + 5) return;
            try
            {
                Require(LiberaFxSceneDepth.IsValid && LiberaFxSceneDepth.Describe().Contains("captured " + shown.name + ","),
                    shown.name + " gives the depth: " + LiberaFxSceneDepth.Describe());
                Require((first.depthTextureMode & DepthTextureMode.Depth) == 0, "The camera before has its own depth mode again.");
                if (change < 3)
                {
                    first = shown;
                    first.enabled = change == 2; // the override is beside it
                    shown = new GameObject(new[] { "Camera without a tag", "Texture camera", "Override camera" }[change]).AddComponent<Camera>();
                    shown.transform.SetPositionAndRotation(first.transform.position, first.transform.rotation);
                    if (change == 1) shown.targetTexture = new RenderTexture(320, 200, 24);
                    if (change == 2)
                    {
                        shown.enabled = false;
                        foreach (var (effect, _) in effects) effect.EffectCameraOverride = shown;
                    }
                    ++change;
                    startFrame = Time.frameCount;
                    return;
                }
                EditorApplication.update -= CheckChange;
                shown.enabled = true;
                shown.tag = "MainCamera"; // for the checks of the end
                foreach (var (effect, _) in effects) effect.Stop();
                startFrame = Time.frameCount;
                EditorApplication.update += CheckEnd;
            }
            catch (Exception error)
            {
                EditorApplication.update -= CheckChange;
                Finish(error);
            }
        }

        // Nobody reads the depth any more: the capture and the camera's extra depth pass have ended. A camera that the game
        // chose stays the source, without a depth pass.
        static void CheckEnd()
        {
            if (Time.frameCount < startFrame + 30) return;
            EditorApplication.update -= CheckEnd;
            try
            {
                Camera.main.Render();
                Require(LiberaFxSceneDepth.HasSource == chosen && !LiberaFxSceneDepth.IsValid, "The capture ends with its readers; only a camera of the game's choice stays: " + chosen);
                Require((Camera.main.depthTextureMode & DepthTextureMode.Depth) == 0, "The camera has its own depth mode again.");
                if (!chosen)
                {
                    chosen = true;
                    LiberaFxSceneDepth.Capture(Camera.main);
                    startFrame = Time.frameCount;
                    EditorApplication.update += CheckEnd;
                    return;
                }
                File.WriteAllText(ResultPath, passed + "PASS: Unity Scene Depth collision matches Unreal (camera capture)\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static string BuiltInWays()
        {
            var report = "";
            foreach (var path in new[] { RenderingPath.Forward, RenderingPath.DeferredShading })
            {
                Camera.main.renderingPath = path;
                report += Looks(path.ToString());
            }
            return report;
        }

        static string UrpWays()
        {
            var report = "";
            foreach (var mode in new[] { "Forward", "Deferred" })
                foreach (var intermediate in new[] { "Always", "Auto" })
                {
                    LiberaVisualScene.SetRenderer("renderingMode", mode);
                    LiberaVisualScene.SetRenderer("intermediateTextureMode", intermediate);
                    report += Looks(mode + ", intermediate texture " + intermediate);
                }
            var asset = GraphicsSettings.currentRenderPipeline;
            asset.GetType().GetProperty("renderScale").SetValue(asset, .5f);
            asset.GetType().GetProperty("supportsCameraDepthTexture").SetValue(asset, false);
            return report + Looks("half render scale, Depth Texture off");
        }

        // The camera draws to its screen and into a texture; the picture shows the step and the floor where they are, also without perspective (#627).
        static string Looks(string label)
        {
            var report = Look(label);
            Camera.main.orthographic = true;
            Camera.main.orthographicSize = 3;
            report += Look(label + ", without perspective");
            Camera.main.orthographic = false;
            return report;
        }

        static string Look(string label)
        {
            var report = "";
            var target = new RenderTexture(320, 200, 24);
            foreach (var texture in new[] { null, target })
            {
                var name = label + (texture ? ", into a texture" : "");
                Graphics.SetRenderTarget(LiberaFxSceneDepth.Texture);
                GL.Clear(false, true, Color.clear); // an old picture must not pass
                Graphics.SetRenderTarget(null);
                Camera.main.targetTexture = texture;
                Camera.main.Render();
                Camera.main.targetTexture = null;
                var rows = new Vector4[4];
                Require(LiberaFxSceneDepth.Mapping(Matrix4x4.identity, rows, 0), name + ": there is a picture.");
                var (right, down, forward, projection) = (rows[0], rows[1], rows[2], rows[3]);
                var picture = LiberaFxSceneDepth.Texture;
                var request = AsyncGPUReadback.Request(picture);
                request.WaitForCompletion();
                var depth = request.GetData<float>();
                foreach (var (x, y, ground) in new[] { (1f, 1f, Step), (-1f, -1f, 0f), (1f, -1f, 0f), (-1f, 1f, 0f) })
                {
                    // As LiberaGpuSceneDepth in GpuParticle.lsl.
                    var place = new Vector4(x, y, ground, 1);
                    var view = new Vector3(Vector4.Dot(right, place), Vector4.Dot(down, place), Vector4.Dot(forward, place));
                    Require(projection.x < 0 == Camera.main.orthographic, name + ": the numbers say whether there is perspective.");
                    var spread = Camera.main.orthographic ? -1 : view.z;
                    var column = (int)((view.x * projection.x / spread * .5f + .5f) * picture.width);
                    var row = (int)((.5f - view.y * projection.y / spread * .5f) * picture.height);
                    var found = depth[row * picture.width + column];
                    Require(Mathf.Abs(found - view.z) < .02f, $"{name}: at ({x}, {y}) the surface is {view.z} away, the picture ({picture.width} x {picture.height}) says {found}.");
                }
                report += name + ": the picture fits\n";
            }
            UnityEngine.Object.Destroy(target);
            return report;
        }

        static LiberaGpuParticle[] Alive(LiberaFxEffect effect)
        {
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(gpu.Length == 1, "The effect runs one GPU Particle.");
            var particles = new LiberaGpuParticle[gpu[0].Capacity];
            gpu[0].ReadbackForDiagnostics(particles);
            return particles.Where(p => p.Alive).ToArray();
        }

        // What the effect's particles did, or an error when they did not fall onto the ground.
        static string Fallen(LiberaFxEffect effect, float ground, string before)
        {
            var alive = Alive(effect);
            var report = $"ground {ground}: alive {alive.Length}";
            if (alive.Length > 0)
                report += $", z {alive.Min(p => p.Position.z):F4} .. {alive.Max(p => p.Position.z):F4}, particle 0 distance {alive[0].Color.x:F4} inside {alive[0].Color.y} hit {alive[0].Color.z}";
            report += "\n";
            var all = before + report;
            Require(alive.Length == 16, "Every particle is alive: " + all);
            Require(alive.Min(p => p.Position.z) > ground, "No particle fell through the ground: " + all);
            Require(alive.Max(p => p.Position.z) < ground + 1, "The particles fell onto the ground: " + all);
            Require(alive.All(p => Mathf.Abs(p.Color.x - (p.Position.z - ground)) < 1e-3f), "Distance is the height above the ground: " + all);
            return report;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            LiberaFxSceneDepth.Release();
            if (SessionState.GetString(ModeKey, "") == "URP") LiberaVisualScene.UsePipeline(previousPipeline);
            SessionState.EraseString(ModeKey);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
