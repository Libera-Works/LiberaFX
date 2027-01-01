using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #239 the desktop preview plays in the Scene view (docs/site/production-workflow.md, Unity step 2). Fixture:
    /// quality-lod.lfxp from the draw-order fixtures (LIBERAFX_DRAW_ORDER_FIXTURES): red, green and blue 1 m sprites,
    /// all three drawn at High by a camera 5 m away. A camera of type SceneView stands in for the Scene view (batch mode
    /// has no Scene view window). Checks, in the built-in pipeline and in URP when installed
    /// (LIBERAFX_SCENE_PREVIEW_REQUIRE_URP=1 makes a missing URP fail):
    /// - the preview's GameObjects live in the edited scene, hidden and never saved (a saved scene does not name them);
    /// - the Scene view camera is the effect's camera input and draws red, green and blue;
    /// - Place at: the preview follows a GameObject as it moves and plays there (out of the view: no colour), and World
    ///   origin brings it back;
    /// - Dispose leaves nothing behind;
    /// - an effect with GPU particles that goes by a delete, by an Undo or with its scene gives back its player and its pool slots
    ///   (gpu-children-small.lfxp). LIBERAFX_SCENE_PREVIEW_ARTIFACTS keeps the captures. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaFxScenePreviewVerification
    {
        const int Width = 320, Height = 240, MinimumPixels = 20;
        const string RootName = "LIBERA FX preview";
        const string ScenePath = "Assets/LiberaFxScenePreviewCheck.unity";
        static readonly List<string> failures = new List<string>();
        static byte[] gpuPackage;
        static int others; // effects that play since before, from another verification in the same editor

        public static void Run()
        {
            Exception failure = null;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
                Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
                var path = Path.Combine(directory, "quality-lod.lfxp");
                Require(File.Exists(path), "Missing fixture " + path);
                var package = File.ReadAllBytes(path);
                gpuPackage = File.ReadAllBytes(Path.Combine(directory, "gpu-children-small.lfxp"));
                Verify(package, "builtin");
                var urp = LiberaVisualScene.CreateUrp(out var note);
                if (urp == null)
                {
                    Require(Environment.GetEnvironmentVariable("LIBERAFX_SCENE_PREVIEW_REQUIRE_URP") != "1", "URP is required: " + note);
                    Debug.LogWarning("SCENEPREVIEW URP skipped: " + note);
                }
                else
                {
                    LiberaVisualScene.UsePipeline(urp);
                    try { Verify(package, "urp"); }
                    finally { LiberaVisualScene.UsePipeline(null); }
                }
            }
            catch (Exception error) { failure = error; }
            finally { AssetDatabase.DeleteAsset(ScenePath); }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("Scene preview FAILED: " + failure);
            else Debug.Log("PASS ScenePreview: the desktop preview plays in the Scene view (built-in and URP), hidden and unsaved, " +
                "with the Scene view camera as its camera input, and follows Place at");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        // An effect that plays in edit mode, whose object goes: Unity calls no OnDisable and no OnDestroy there.
        static void PlayAndLose(byte[] package, Camera camera, string label, bool gpu, Action<GameObject> lose)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(package);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var (slots, pending) = (LiberaGpuPool.Read().usedSlots, LiberaGpuParticleRuntime.PendingRetirements);
            var owner = new GameObject("Deleted effect");
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, label + ": " + effect.LastError);
            effect.EffectCameraOverride = camera;
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, label + ": " + effect.LastError);
            Check(LiberaFxEditModeEffects.Count == others + 1, label + ": an effect that plays in edit mode is known.");
            var particles = Array.Empty<LiberaGpuParticleRuntime>();
            if (gpu)
            {
                Require(effect.SendSignal("Child", Vector3.zero) == NativeResult.Ok, label + ": " + effect.LastError);
                for (var frame = 1; frame <= 12; ++frame)
                    Require(effect.AdvancePreview(frame / 60.0) == NativeResult.Ok, label + ": " + effect.LastError);
                particles = effect.GpuParticles();
                Check(particles.Length > 0 && Array.TrueForAll(particles, item => item.IsConfigured) && LiberaGpuPool.Read().usedSlots > slots,
                    label + ": GPU particles play and hold slots of the pools (" + particles.Length + ").");
            }
            lose(owner);
            Check(!owner && !effect, label + ": the object is gone.");
            LiberaFxEditModeEffects.ReleaseDestroyed(); // the editor does it in its next update
            Check(LiberaFxEditModeEffects.Count == others && effect.PlayingHost == null, label + ": a deleted effect was not released.");
            Check(Array.TrueForAll(particles, item => !item.IsConfigured), label + ": GPU particles of a deleted effect were not released.");
            var left = LiberaGpuPool.Read().usedSlots;
            var waits = LiberaGpuParticleRuntime.PendingRetirements - pending; // a slot that was drawn waits for the GPU
            Check(left <= slots + waits, label + $": {left - slots} pool slots are still held and {waits} wait for the GPU.");
            Object.DestroyImmediate(asset);
            Object.DestroyImmediate(bindings);
        }

        static void Verify(byte[] package, string label)
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            LiberaFxLodViews.Reset();
            LiberaFxEditModeEffects.ReleaseDestroyed();
            others = LiberaFxEditModeEffects.Count;
            var camera = MakeSceneViewCamera();
            var link = new LiberaFxTestPreviewLink();
            var preview = link.Preview;
            preview.SceneCamera = () => camera;
            var anchor = new GameObject("Preview anchor");
            try
            {
                Require(link.Feed(LiberaFxWssPreviewVerification.Control("{\"type\":\"preview_quality\",\"tier\":2}")),
                    label + ": the tier was not taken.");
                Require(link.Feed(LiberaFxWssPreviewVerification.Program(1, package)),
                    label + ": the program did not play: " + link.Live.StatusText);
                Require(link.Feed(LiberaFxWssPreviewVerification.Playback(2, 1, 0.1)), label + ": playback was not taken.");
                preview.Tick();

                var instance = preview.Instance(0);
                var root = preview.Root;
                Check(root && root.gameObject.hideFlags == HideFlags.HideAndDontSave && instance.gameObject.hideFlags == HideFlags.HideAndDontSave,
                    label + ": the preview's GameObjects are hidden and never saved.");
                // HideAndDontSave GameObjects belong to no scene (not a preview scene of their own), so the editor's cameras
                // draw them among the edited scene.
                Check(instance.transform.parent == root && !EditorSceneManager.IsPreviewScene(instance.gameObject.scene),
                    label + ": the preview is not in a preview scene of its own (found scene '" + instance.gameObject.scene.name + "').");
                Check(instance.EffectCameraOverride == camera, label + ": the Scene view camera is the effect's camera input.");

                var (red, green, blue) = Count(Capture(camera, label + ".origin"));
                Check(red > MinimumPixels && green > MinimumPixels && blue > MinimumPixels,
                    $"{label}, World origin: the Scene view draws red, green and blue (red {red} green {green} blue {blue}).");

                EditorSceneManager.SaveScene(scene, ScenePath);
                Check(!File.ReadAllText(ScenePath).Contains("LIBERA FX"), label + ": the saved scene names a preview GameObject.");

                // Place at a GameObject: the root follows it as it moves. The sprites simulate in world space, so the ones
                // already spawned stay; a fresh program (the editor's next Send) spawns them at the GameObject.
                preview.PlaceAt(anchor.transform);
                anchor.transform.position = new Vector3(50, 0, 0);
                preview.Tick();
                Check(Vector3.Distance(root.position, anchor.transform.position) < 1e-4, label + ": the preview follows the selected GameObject.");
                Require(link.Feed(LiberaFxWssPreviewVerification.Program(3, package)) &&
                    link.Feed(LiberaFxWssPreviewVerification.Playback(4, 3, 0.1)), label + ": the second program was not taken.");
                preview.Tick();
                (red, green, blue) = Count(Capture(camera, label + ".moved"));
                Check(red == 0 && green == 0 && blue == 0,
                    $"{label}, placed at a GameObject 50 m aside: nothing in view (red {red} green {green} blue {blue}).");

                preview.PlaceAt(null);
                Require(link.Feed(LiberaFxWssPreviewVerification.Program(5, package)) &&
                    link.Feed(LiberaFxWssPreviewVerification.Playback(6, 5, 0.1)), label + ": the third program was not taken.");
                preview.Tick();
                (red, _, _) = Count(Capture(camera, label + ".back"));
                Check(preview.Root.position == Vector3.zero && red > MinimumPixels, $"{label}, World origin again: red draws ({red}).");
            }
            finally
            {
                link.Dispose();
                Object.DestroyImmediate(anchor);
            }
            var left = 0;
            foreach (var gameObject in Resources.FindObjectsOfTypeAll<GameObject>())
                if (gameObject.name.StartsWith("LIBERA FX", StringComparison.Ordinal)) left++;
            Check(left == 0, label + ": Dispose left " + left + " preview GameObjects.");
            // In edit mode Unity calls no OnDestroy, so the buffers of an effect stay unless somebody releases them.
            Check(LiberaFxEditModeEffects.Count == others, label + ": " + (LiberaFxEditModeEffects.Count - others) + " effects of the preview were not released.");
            PlayAndLose(package, camera, label + ", deleted", false, Object.DestroyImmediate);
            PlayAndLose(gpuPackage, camera, label + ", GPU, deleted", true, Object.DestroyImmediate);
            PlayAndLose(gpuPackage, camera, label + ", GPU, undone", true, owner =>
            {
                Undo.RegisterCreatedObjectUndo(owner, "Create effect");
                Undo.PerformUndo();
            });
            PlayAndLose(gpuPackage, camera, label + ", GPU, scene closed", true, owner =>
            {
                var second = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Additive);
                EditorSceneManager.MoveGameObjectToScene(owner, second);
                EditorSceneManager.CloseScene(second, true);
            });
            Object.DestroyImmediate(camera.gameObject);
        }

        // Stands in for the Scene view: a camera of type SceneView 5 m in front of the origin.
        static Camera MakeSceneViewCamera()
        {
            var camera = new GameObject("Scene view camera").AddComponent<Camera>();
            camera.cameraType = CameraType.SceneView;
            camera.fieldOfView = 2 * Mathf.Atan(2.2f / 5) * Mathf.Rad2Deg;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 100;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.aspect = (float)Width / Height;
            camera.transform.position = new Vector3(0, 0, -5);
            camera.transform.LookAt(Vector3.zero);
            return camera;
        }

        static (int red, int green, int blue) Count(Color32[] pixels)
        {
            int red = 0, green = 0, blue = 0;
            foreach (var pixel in pixels)
            {
                bool High(byte value) => value > 128;
                bool Low(byte value) => value < 64;
                if (High(pixel.r) && Low(pixel.g) && Low(pixel.b)) red++;
                else if (Low(pixel.r) && High(pixel.g) && Low(pixel.b)) green++;
                else if (Low(pixel.r) && Low(pixel.g) && High(pixel.b)) blue++;
            }
            return (red, green, blue);
        }

        static Color32[] Capture(Camera camera, string name)
        {
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 };
            var image = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                var request = new RenderPipeline.StandardRequest { destination = target };
                if (GraphicsSettings.currentRenderPipeline != null && RenderPipeline.SupportsRenderRequest(camera, request))
                    RenderPipeline.SubmitRenderRequest(camera, request);
                else
                {
                    camera.targetTexture = target;
                    camera.Render();
                    camera.targetTexture = null;
                }
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                image.Apply();
                LiberaTestCapture.Save(image, "image");
                var artifacts = Environment.GetEnvironmentVariable("LIBERAFX_SCENE_PREVIEW_ARTIFACTS");
                if (!string.IsNullOrEmpty(artifacts))
                {
                    Directory.CreateDirectory(artifacts);
                    File.WriteAllBytes(Path.Combine(artifacts, name + ".png"), image.EncodeToPNG());
                }
                return image.GetPixels32();
            }
            finally
            {
                RenderTexture.active = previous;
                target.Release();
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(image);
            }
        }

        static void Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
