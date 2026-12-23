using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #112 Post Process Screens in Unity (docs/design/post-process.md): Run in the built-in pipeline, RunUrp in URP with
    /// LiberaFxPostProcessFeature on the renderer.
    /// The fixture has two Screens: a flash (exposure 1, flash red = time, distance falloff 5..15 m, screen
    /// falloff, priority 2) and an Override vignette .5 at priority 1. The effect plays 10 m in front of the camera,
    /// so the flash takes part at weight .5.
    /// Checks: LiberaFxPostProcess.Merge gives exposure .5, vignette .5 and the blur centre on the effect; a camera
    /// render with the composite brightens and reddens the centre and darkens the corners against the same render
    /// with the pass disabled; facing away, the flash fades off screen. RunUrp also plays a Screen with bloom 2 (weight 1):
    /// URP's own Bloom has 2 more while the camera renders, and its own value again after it.
    /// Fixtures: dotnet run --project Tests -- --post-process-fixtures DIR (post-process.lfxp, post-process-bloom.lfxp, DIR must be new);
    /// set LIBERAFX_POST_PROCESS_FIXTURE_DIR=DIR.
    /// Run them in a dedicated project (no -quit); they exit the Editor and write post-process-verification.txt beside Assets.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPostProcessVerification
    {
        const string Key = "LiberaPostProcessVerification.Active";
        const string UrpKey = "LiberaPostProcessVerification.Urp";
        const int Size = 128;
        static LiberaFxEffect effect, bloom;
        static RenderPipelineAsset previousPipeline;
        static Camera camera;
        static int startFrame;
        static string ProjectDirectory => Directory.GetParent(Application.dataPath).FullName;
        static string ResultPath => Path.Combine(ProjectDirectory, "post-process-verification.txt");

        static LiberaPostProcessVerification()
        {
            EditorApplication.playModeStateChanged += Changed;
        }

        public static void Run() => Start(false);

        /// <summary>The same in URP, and the bloom, which the built-in pipeline does not have.</summary>
        public static void RunUrp() => Start(true);

        static bool Urp => SessionState.GetBool(UrpKey, false);

        static void Start(bool urp)
        {
            SessionState.SetBool(UrpKey, urp);
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode)
            {
                return;
            }
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_POST_PROCESS_FIXTURE_DIR");
                var path = Path.Combine(directory ?? "", "post-process.lfxp");
                Require(Path.IsPathRooted(directory ?? "") && File.Exists(path), "Set LIBERAFX_POST_PROCESS_FIXTURE_DIR.");
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                if (Urp)
                {
                    var pipeline = LiberaVisualScene.CreateUrpWithPostProcess(out var note);
                    Require(pipeline != null, "URP: " + note);
                    LiberaVisualScene.UsePipeline(pipeline);
                }
                Require((GraphicsSettings.currentRenderPipeline != null) == Urp, "The pipeline in use is the one to check.");
                Require(LiberaFxPostProcess.TryGetComposite(out _, out _), "Resources/LiberaPostProcess.compute (kernel Composite) is unavailable.");
                Time.captureDeltaTime = 1f / 60f;
                camera = new GameObject("Post Process camera").AddComponent<Camera>();
                camera.transform.SetPositionAndRotation(Vector3.zero, Quaternion.identity);
                camera.fieldOfView = 90;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = new Color(0.5f, 0.5f, 0.5f, 1);
                camera.allowHDR = false;
                camera.allowMSAA = false;
                camera.tag = "MainCamera";

                effect = Play(path);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error)
            {
                Finish(error, "");
            }
        }

        static LiberaFxEffect Play(string path)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(path));
            var owner = new GameObject("Post Process effect");
            owner.transform.position = new Vector3(0, 0, 10);
            owner.SetActive(false);
            var player = owner.AddComponent<LiberaFxEffect>();
            Require(player.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok, "Configure: " + player.LastError);
            owner.SetActive(true);
            Require(player.Play() == NativeResult.Ok, "Play: " + player.LastError);
            return player;
        }

        static void Check()
        {
            if (Time.frameCount < startFrame + 30 || effect.EffectTime < 0.5)
            {
                return;
            }
            EditorApplication.update -= Check;
            var report = "";
            try
            {
                Require(string.IsNullOrEmpty(effect.LastError), "No error: " + effect.LastError);
                var block = new float[LiberaFxPostProcess.Parameters];
                Require(LiberaFxPostProcess.Merge(camera, block), "The Screens take part for the camera.");
                report += "block exposure=" + block[0] + " vignette=" + block[6] + " flashR=" + block[8] +
                    " blur centre=" + block[12] + "," + block[13] + " time=" + effect.EffectTime + "\n";
                Require(Mathf.Abs(block[0] - 0.5f) < 1e-3f, "Exposure 1 at weight .5 (" + block[0] + ").");
                Require(Mathf.Abs(block[6] - 0.5f) < 1e-3f, "Override vignette .5 (" + block[6] + ").");
                Require(block[8] > 0.1f, "Flash red follows time at weight .5 (" + block[8] + ").");
                Require(Mathf.Abs(block[12] - 0.5f) < 1e-3f && Mathf.Abs(block[13] - 0.5f) < 1e-3f, "Blur centre on the effect.");

                LiberaFxPostProcess.Enabled = false;
                var baseline = Render("off");
                LiberaFxPostProcess.Enabled = true;
                var processed = Render("on");
                var baseCentre = baseline[Size / 2 * Size + Size / 2];
                var centre = processed[Size / 2 * Size + Size / 2];
                var baseCorner = baseline[1 * Size + 1];
                var corner = processed[1 * Size + 1];
                report += "centre off=" + baseCentre + " on=" + centre + "; corner off=" + baseCorner + " on=" + corner + "\n";
                Require(centre.g > baseCentre.g + 10, "Exposure brightens the centre.");
                Require(centre.r > centre.g + 20, "The red flash adds at the centre.");
                Require(corner.g + 10 < baseCorner.g, "The vignette darkens the corners.");

                camera.transform.rotation = Quaternion.Euler(0, 180, 0);
                Require(LiberaFxPostProcess.Merge(camera, block), "The Override vignette still takes part facing away.");
                report += "facing away exposure=" + block[0] + " vignette=" + block[6] + "\n";
                Require(Mathf.Abs(block[0]) < 1e-3f, "Facing away, the flash fades off screen.");
                if (Urp)
                {
                    effect.Stop(); // its Override vignette would clear the bloom of a lower priority
                    bloom = Play(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_POST_PROCESS_FIXTURE_DIR"), "post-process-bloom.lfxp"));
                    startFrame = Time.frameCount;
                    EditorApplication.update += CheckBloom;
                    return;
                }
                File.WriteAllText(ResultPath, report + "PASS: Unity merges Post Process Screens per camera and the composite changes the image\n");
                Finish(null, report);
            }
            catch (Exception error)
            {
                Finish(error, report);
            }
        }

        static void CheckBloom()
        {
            if (Time.frameCount < startFrame + 5) return;
            EditorApplication.update -= CheckBloom;
            var report = "";
            void During(ScriptableRenderContext context, Camera rendered) => report += "during " + BloomIntensity() + "\n";
            try
            {
                var before = BloomIntensity();
                // Heard before LIBERA FX takes its value back: it listens from its first camera with bloom on.
                RenderPipelineManager.endCameraRendering += During;
                var block = new float[LiberaFxPostProcess.Parameters];
                Require(LiberaFxPostProcess.Merge(camera, block) && Mathf.Abs(block[LiberaFxPostProcess.BloomIntensity] - 2) < 1e-3f, "The Screen asks for bloom 2 (" + block[LiberaFxPostProcess.BloomIntensity] + ").");
                Render("bloom");
                var after = BloomIntensity();
                report = "bloom before " + before + "\n" + report + "after " + after + "\n";
                Require(report.Contains("during " + (before + 2) + "\n"), "URP's Bloom has 2 more while the camera renders.");
                Require(after == before, "URP's Bloom has its own value again.");
                File.WriteAllText(ResultPath, report + "PASS: Unity merges Post Process Screens per camera in URP, the composite changes the image and the bloom reaches URP's own\n");
                Finish(null, report);
            }
            catch (Exception error)
            {
                Finish(error, report);
            }
            finally
            {
                RenderPipelineManager.endCameraRendering -= During;
            }
        }

        // URP's own Bloom in the volume stack, through reflection: the Editor assembly references neither URP nor its core.
        static float BloomIntensity()
        {
            var type = Type.GetType("UnityEngine.Rendering.Universal.Bloom, Unity.RenderPipelines.Universal.Runtime");
            var managers = Type.GetType("UnityEngine.Rendering.VolumeManager, Unity.RenderPipelines.Core.Runtime");
            var manager = managers.GetProperty("instance").GetValue(null);
            var stack = managers.GetProperty("stack").GetValue(manager);
            var bloomOfStack = stack.GetType().GetMethod("GetComponent", new[] { typeof(Type) }).Invoke(stack, new object[] { type });
            var intensity = type.GetField("intensity").GetValue(bloomOfStack);
            return (float)intensity.GetType().GetProperty("value").GetValue(intensity);
        }

        // One camera render into a 128x128 target (pixels bottom row first); also written as a PNG.
        static Color32[] Render(string label)
        {
            var target = new RenderTexture(Size, Size, 24);
            var pixels = new Texture2D(Size, Size, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, "pixels");
                File.WriteAllBytes(Path.Combine(ProjectDirectory, "post-process-" + label + ".png"), pixels.EncodeToPNG());
                return pixels.GetPixels32();
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                UnityEngine.Object.Destroy(pixels);
                UnityEngine.Object.Destroy(target);
            }
        }

        static void Require(bool condition, string message)
        {
            if (!condition)
            {
                throw new InvalidOperationException(message);
            }
        }

        static void Finish(Exception error, string report)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            LiberaFxPostProcess.Enabled = true;
            if (effect) effect.Stop();
            if (bloom) bloom.Stop();
            if (Urp) LiberaVisualScene.UsePipeline(previousPipeline);
            SessionState.EraseBool(UrpKey);
            if (error != null)
            {
                File.WriteAllText(ResultPath, report + "FAIL: " + error + "\n");
            }
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
