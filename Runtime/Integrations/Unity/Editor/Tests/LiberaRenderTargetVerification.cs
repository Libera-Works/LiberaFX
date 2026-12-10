using System;
using System.IO;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Render targets (docs/design/post-process.md §2.1) until Unity implements them (§5 R3): a renderer under a
    /// Render Texture target is skipped, not drawn into the scene; Framebuffer renderers draw as before. Same
    /// contract as Godot's render_target_skip_smoke.gd.
    /// Fixtures: CommentImageSmokeTests --render-target-fixtures DIR (framebuffer-default, cpu-, gpu- and
    /// direct-distortion.lfxp); set LIBERAFX_RENDER_TARGET_FIXTURE_DIR=DIR. RunSkip enters Play Mode and exits the
    /// Editor itself (no -quit).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaRenderTargetVerification
    {
        const string Key = "LiberaRenderTargetVerification.Active";
        const int Size = 256;
        static readonly string[] Names = { "framebuffer-default", "cpu-distortion", "gpu-distortion", "direct-distortion" };
        static LiberaFxSpawnableComponent effect;
        static Camera camera;
        static RenderTexture target;
        static int item, after;
        static double deadline;
        static string report = "";

        static LiberaRenderTargetVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void RunSkip()
        {
            try
            {
                Require(Path.IsPathRooted(Root), "Set LIBERAFX_RENDER_TARGET_FIXTURE_DIR to an absolute fixture folder.");
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                SessionState.SetBool(Key, true);
                EditorSettings.enterPlayModeOptionsEnabled = false;
                EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
            }
            catch (Exception error) { Finish(error); }
        }

        static string Root => Environment.GetEnvironmentVariable("LIBERAFX_RENDER_TARGET_FIXTURE_DIR") ?? "";

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureDeltaTime = 1f / 60;
                camera = new GameObject("Render target camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.orthographic = true;
                camera.orthographicSize = 8;
                camera.transform.position = new Vector3(0, 0, -20);
                camera.farClipPlane = 100;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                target = new RenderTexture(Size, Size, 24);
                target.Create();
                camera.targetTexture = target;
                deadline = EditorApplication.timeSinceStartup + 300;
                item = 0;
                Setup();
                EditorApplication.update += Tick;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Setup()
        {
            var name = Names[item];
            var path = Path.Combine(Root, name + ".lfxp");
            Require(File.Exists(path), name + ".lfxp exists in " + Root);
            var bytes = File.ReadAllBytes(path);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            // The fixture's GPU Particle id is fresh per compile: read it from the package manifest.
            var program = Regex.Match(Encoding.UTF8.GetString(bytes), @"""programs"":\[\{""nodeId"":""([0-9a-f-]{36})""");
            if (program.Success)
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = program.Groups[1].Value, spawnRate = 1, sizeScale = 1 } });
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, name + ": configure");
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, name + ": plays (" + effect.LastError + ")");
            // GPU particles emit one per second: advance past the first births.
            var elapsed = 0.0;
            for (var step = 0; step < 120; ++step)
            {
                elapsed += 1.0 / 60;
                Require(effect.AdvancePreview(elapsed) == NativeResult.Ok, name + ": advances (" + effect.LastError + ")");
            }
            after = Time.frameCount + 3;
        }

        static void Tick()
        {
            try
            {
                Require(EditorApplication.timeSinceStartup < deadline, "Timeout");
                if (Time.frameCount < after) return;
                var name = Names[item];
                Require(string.IsNullOrEmpty(effect.LastError), name + ": no playback error: " + effect.LastError);
                var pixels = Pixels(name);
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                var gpuDraws = 0;
                foreach (var runtime in gpu) gpuDraws += runtime.DrawCount;
                var submissions = effect.RenderStatistics.activeSubmissions;
                var line = name + ": pixels " + pixels + ", submissions " + submissions + ", GPU runtimes " + gpu.Length + ", GPU draws " + gpuDraws;
                Debug.Log(line);
                if (item == 0)
                    Require(pixels > 20, "The Framebuffer sprite draws: " + line);
                else
                {
                    Require(pixels == 0 && submissions == 0 && gpuDraws == 0, "A renderer under a Render Texture target draws nothing: " + line);
                    Require(name != "gpu-distortion" || gpu.Length == 1, "The skipped GPU particle still simulates: " + line);
                }
                report += line + "\n";
                effect.Stop();
                Object.Destroy(effect.gameObject);
                if (++item == Names.Length)
                {
                    Finish(null);
                    return;
                }
                Setup();
            }
            catch (Exception error) { Finish(error); }
        }

        static int Pixels(string name)
        {
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Size, Size, TextureFormat.RGBA32, false);
            image.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            var count = 0;
            foreach (var c in image.GetPixels32())
                if (Math.Max(c.r, Math.Max(c.g, c.b)) > 5) count++;
            var artifacts = Environment.GetEnvironmentVariable("LIBERAFX_RENDER_TARGET_ARTIFACTS");
            if (!string.IsNullOrEmpty(artifacts))
            {
                Directory.CreateDirectory(artifacts);
                File.WriteAllBytes(Path.Combine(artifacts, name + ".png"), image.EncodeToPNG());
            }
            Object.Destroy(image);
            return count;
        }

        static void Set(object owner, string name, object value) =>
            owner.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(owner, value);

        static void Finish(Exception error)
        {
            EditorApplication.update -= Tick;
            SessionState.EraseBool(Key);
            if (error != null) Debug.LogError("Render target skip FAILED: " + error);
            else Debug.Log(report + "PASS: Unity draws Framebuffer renderers and skips renderers under a Render Texture target");
            EditorApplication.Exit(error == null ? 0 : 1);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
