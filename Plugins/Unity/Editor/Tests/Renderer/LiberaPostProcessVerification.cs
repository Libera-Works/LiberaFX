using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #112 Post Process Screens in Unity (docs/design/post-process.md), built-in pipeline.
    /// The fixture has two Screens: a flash (exposure 1, flash red = time, distance falloff 5..15 m, screen
    /// falloff, priority 2) and an Override vignette .5 at priority 1. The effect plays 10 m in front of the camera,
    /// so the flash takes part at weight .5.
    /// Checks: LiberaFxPostProcess.Merge gives exposure .5, vignette .5 and the blur centre on the effect; a camera
    /// render with the composite brightens and reddens the centre and darkens the corners against the same render
    /// with the pass disabled; facing away, the flash fades off screen.
    /// Fixture: dotnet run --project Tests -- --post-process-fixtures DIR (post-process.lfxp, DIR must be new);
    /// set LIBERAFX_POST_PROCESS_FIXTURE_DIR=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaPostProcessVerification.Run in a dedicated project (no -quit); it exits the
    /// Editor and writes post-process-verification.txt beside Assets.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPostProcessVerification
    {
        const string Key = "LiberaPostProcessVerification.Active";
        const int Size = 128;
        static LiberaFxEffect effect;
        static Camera camera;
        static int startFrame;
        static string ProjectDirectory => Directory.GetParent(Application.dataPath).FullName;
        static string ResultPath => Path.Combine(ProjectDirectory, "post-process-verification.txt");

        static LiberaPostProcessVerification()
        {
            EditorApplication.playModeStateChanged += Changed;
        }

        public static void Run()
        {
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
                Require(GraphicsSettingsPipelineIsBuiltIn(), "This verification runs in the built-in pipeline.");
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

                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(path));
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var owner = new GameObject("Post Process effect");
                owner.transform.position = new Vector3(0, 0, 10);
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error)
            {
                Finish(error, "");
            }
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
                File.WriteAllText(ResultPath, report + "PASS: Unity merges Post Process Screens per camera and the composite changes the image\n");
                Finish(null, report);
            }
            catch (Exception error)
            {
                Finish(error, report);
            }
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

        static bool GraphicsSettingsPipelineIsBuiltIn()
        {
            return UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline == null;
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
            if (effect)
            {
                effect.Stop();
            }
            if (error != null)
            {
                File.WriteAllText(ResultPath, report + "FAIL: " + error + "\n");
            }
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
