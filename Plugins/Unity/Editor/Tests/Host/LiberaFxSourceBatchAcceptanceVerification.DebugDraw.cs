using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // Debug draw payloads in Play Mode: preview transfer opt-in, labels and debug models.
    public static partial class LiberaFxSourceBatchAcceptanceVerification
    {
        private const string DebugPlayPending = "LiberaFx.SourceBatchDebugDraw.Pending";
        private const string DebugPlayResult = "LiberaFx.SourceBatchDebugDraw.Result";
        private const string DebugPlayStarted = "LiberaFx.SourceBatchDebugDraw.Started";

        public static void RunDebugDrawPayloadBatch()
        {
            RequireIsolatedProject();
            Require(!EditorApplication.isPlayingOrWillChangePlaymode,
                "The isolated Editor is already changing Play Mode.");
            SessionState.SetBool(DebugPlayPending, true);
            SessionState.SetInt(DebugPlayResult, 2);
            SessionState.SetString(DebugPlayStarted, DateTime.UtcNow.Ticks.ToString());
            RegisterDebugPlayModeCallbacks();
            EditorApplication.EnterPlaymode();
        }

        private static void DebugPlayModeChanged(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(DebugPlayPending, false)) return;
            if (state == PlayModeStateChange.EnteredPlayMode)
            {
                EditorApplication.update += RunDebugDrawOnPlayModeUpdate;
            }
            else if (state == PlayModeStateChange.EnteredEditMode)
            {
                var result = SessionState.GetInt(DebugPlayResult, 2);
                SessionState.SetBool(DebugPlayPending, false);
                LiberaVerification.End(result);
            }
        }

        private static void RunDebugDrawOnPlayModeUpdate()
        {
            EditorApplication.update -= RunDebugDrawOnPlayModeUpdate;
            try
            {
                Require(Application.isPlaying, "Debug draw acceptance must run in the actual game loop.");
                RunDebugDrawPayloadInPlayMode();
                SessionState.SetInt(DebugPlayResult, 0);
            }
            catch (Exception error)
            {
                File.WriteAllText(Path.Combine(ProjectRoot, "source-batch-debug-draw-result.txt"),
                    "FAIL\n" + error);
                Debug.LogException(error);
                SessionState.SetInt(DebugPlayResult, 2);
            }
            finally
            {
                EditorApplication.ExitPlaymode();
            }
        }

        private static void CheckDebugPlayModeTimeout()
        {
            if (SessionState.GetBool(DebugPlayPending, false) &&
                long.TryParse(SessionState.GetString(DebugPlayStarted, ""), out var started) &&
                DateTime.UtcNow.Ticks - started > TimeSpan.FromMinutes(3).Ticks)
            {
                SessionState.SetBool(DebugPlayPending, false);
                Debug.LogError("Source-batch debug draw Play Mode verification timed out.");
                LiberaVerification.End(2);
            }
        }

        private static void RunDebugDrawPayloadInPlayMode()
        {
            RequireIsolatedProject();
            Require(Application.isPlaying, "Run this check only in actual Unity Play Mode.");
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DEBUG_DRAW_FIXTURE_DIR");
            Require(Path.IsPathRooted(directory ?? ""),
                "Supply the absolute directory containing compiler-produced preview/distribution LFXP files.");
            var previewPath = Path.Combine(directory, "engine-preview.lfxp");
            var textPath = Path.Combine(directory, "text-preview.lfxp");
            var distributionPath = Path.Combine(directory, "distribution.lfxp");
            Require(File.Exists(previewPath) && File.Exists(textPath) && File.Exists(distributionPath),
                "The compiler-produced preview, text-preview and distribution fixtures are required.");

            var scene = UnityEngine.SceneManagement.SceneManager.GetActiveScene();
            var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
            primitive.SetActive(false);
            var mesh = primitive.GetComponent<MeshFilter>().sharedMesh;
            var shader = Shader.Find("Unlit/Color");
            Require(shader && shader.isSupported, "The isolated project requires a supported Unlit/Color shader.");
            var material = new Material(shader) { color = Color.green };
            var cameraObject = new GameObject("LIBERA FX preview debug render-target camera");
            UnityEngine.SceneManagement.SceneManager.MoveGameObjectToScene(cameraObject, scene);
            var camera = cameraObject.AddComponent<Camera>();
            camera.enabled = false;
            camera.orthographic = true;
            camera.orthographicSize = 2;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.cullingMask = -1;
            var target = new RenderTexture(128, 128, 24, RenderTextureFormat.ARGB32);
            var pixels = new Texture2D(128, 128, TextureFormat.RGBA32, false);
            var previousTarget = RenderTexture.active;
            LiberaFxUnityBindingAsset debugBindings = null;
            LiberaFxUnityBindingAsset modelBindings = null;
            LiberaFxEffectAsset previewAsset = null;
            LiberaFxEffectAsset textAsset = null;
            LiberaFxEffectAsset distributionAsset = null;
            LiberaFxEffectAsset modelAsset = null;
            GameObject previewOwner = null;
            GameObject textOwner = null;
            GameObject distributionOwner = null;
            GameObject modelOwner = null;
            try
            {
                Require(target.Create(), "Could not create the isolated preview render target.");
                debugBindings = CreateBindings("/Engine/BasicShapes/Cube.Cube", mesh, material);
                previewAsset = CreatePackage(previewPath);
                textAsset = CreatePackage(textPath);
                distributionAsset = CreatePackage(distributionPath);

                VerifyDebugTransferOptIn(scene, debugBindings, File.ReadAllBytes(previewPath));
                var preview = Start(previewAsset, debugBindings, "compiler preview debug package", scene, out previewOwner);
                var text = Start(textAsset, debugBindings, "compiler text preview package", scene, out textOwner);
                var labels = Labels(scene);
                Require(labels.Length == 2 && labels.Any(label => label.text == "PRIVATE_DEBUG_ONLY_日本語"),
                    "Preview packages did not create their real world TextMesh labels.");
                var previewModel = DebugModels(scene).SingleOrDefault();
                Require(previewModel, "Compiler preview did not opt in the Debug Model draw.");
                var filter = previewModel.GetComponent<MeshFilter>();
                var renderer = previewModel.GetComponent<MeshRenderer>();
                Require(filter && filter.sharedMesh == mesh && renderer &&
                    renderer.sharedMaterial == material && previewModel.activeInHierarchy,
                    "Preview Debug Model did not bind the actual Unity mesh/material or become visible.");
                Require(Vector3.Distance(previewModel.transform.position, new Vector3(17, 23, 31)) < 0.001f,
                    "Preview Debug Model did not apply the compiler-authored world matrix.");

                previewModel.layer = 0;
                camera.transform.position = new Vector3(17, 23, 21);
                camera.transform.LookAt(new Vector3(17, 23, 31));
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, 128, 128), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, "pixels");
                var capturedPixels = pixels.GetPixels32();
                var greenPixels = capturedPixels.Count(pixel => pixel.g > 100 && pixel.g > pixel.r * 1.4f);
                var coloredPixels = capturedPixels.Count(pixel => pixel.r + pixel.g + pixel.b > 30);
                var maxGreen = capturedPixels.Max(pixel => pixel.g);
                File.WriteAllBytes(Path.Combine(ProjectRoot, "source-batch-debug-model.png"), pixels.EncodeToPNG());
                Require(greenPixels > 32,
                    "The real preview Model did not produce green pixels in the Unity camera render target: " +
                    "greenPixels=" + greenPixels + ", coloredPixels=" + coloredPixels + ", maxGreen=" + maxGreen +
                    ", rendererVisible=" + renderer.isVisible + ", bounds=" + renderer.bounds +
                    ", viewport=" + camera.WorldToViewportPoint(previewModel.transform.position) +
                    ", graphics=" + SystemInfo.graphicsDeviceType + "/" + SystemInfo.graphicsDeviceName + ".");

                var elapsed = preview.EffectTime;
                var scopes = preview.ActiveRenderScopeCount;
                preview.ClearPreviewDebugDraw();
                Require(Labels(scene).Length == 1 && !previewModel.activeInHierarchy && preview.EffectTime == elapsed &&
                    preview.ActiveRenderScopeCount == scopes && preview.State != LiberaFxEffectState.Finished,
                    "Clearing one instance affected the other instance or retained a preview draw.");
                Require(preview.Restart() == NativeResult.Ok && Labels(scene).Length == 1 &&
                    DebugModels(scene).Length == 0,
                    "Local restart resurrected preview-only draws after disconnect.");
                Require(preview.Stop() == NativeResult.Ok && preview.ActiveRenderScopeCount == 0,
                    "Stop did not retire the preview scope.");
                Require(text.Stop() == NativeResult.Ok, "Stop failed for the compiler text-preview package.");
                Require(Labels(scene).Length == 0, "Text preview Stop retained its label.");

                var distribution = Start(distributionAsset, debugBindings,
                    "compiler distribution package", scene, out distributionOwner);
                Require(Labels(scene).Length == 0 && DebugModels(scene).Length == 0,
                    "Distribution package unexpectedly created preview-only Text or Model draws.");
                Require(distribution.Stop() == NativeResult.Ok, "Distribution package Stop failed.");

                modelBindings = CreateBindings("/Game/LiberaFxSamples/Cube.Cube", mesh, material, "builtin:unlit-color");
                modelAsset = CreatePackage(Path.Combine(
                    Environment.GetEnvironmentVariable("LIBERAFX_MODEL_DRAW_FIXTURE_DIR") ?? "", "Cube.lfxp"));
                var ordinary = Start(modelAsset, modelBindings, "ordinary authored model", scene, out modelOwner);
                var ordinaryRenderer = ordinary.InspectDrawNodes().Single();
                var ordinaryScopeCount = ordinary.ActiveRenderScopeCount;
                var ordinaryElapsed = ordinary.EffectTime;
                ordinary.ClearPreviewDebugDraw();
                Require(ordinary.EffectTime == ordinaryElapsed &&
                    ordinary.ActiveRenderScopeCount == ordinaryScopeCount &&
                    ordinary.InspectDrawNodes().Single() == ordinaryRenderer,
                    "Disconnect-style debug clear stopped or replaced ordinary ModelDraw playback.");
                Require(ordinary.Stop() == NativeResult.Ok &&
                    ordinary.RenderStatistics.activeSubmissions == 0 && !ordinary.InspectDrawNodes().Any(),
                    "Stop did not retire the ordinary ModelDraw renderer.");

                // Scope retirement must release both kinds of debug-owned objects.
                Object.DestroyImmediate(previewOwner);
                previewOwner = null;
                preview = Start(previewAsset, debugBindings, "preview retirement", scene, out previewOwner);
                Require(Labels(scene).Length == 1 && DebugModels(scene).Length == 1,
                    "Preview retirement setup did not create both opt-in draw types.");
                Require(preview.ForceTerminate() == NativeResult.Ok &&
                    preview.ActiveRenderScopeCount == 0 && Labels(scene).Length == 0 &&
                    DebugModels(scene).Length == 0,
                    "Effect retirement retained preview Text/Model draw resources.");
                File.WriteAllText(Path.Combine(ProjectRoot, "source-batch-debug-draw-result.txt"),
                    "PASS: compiler preview Text+Model, camera pixels, distribution exclusion, clear/disconnect preservation, Stop and retirement\n");
                Debug.Log("PASS source-batch debug-draw payload acceptance.");
            }
            finally
            {
                RenderTexture.active = previousTarget;
                if (previewOwner) { previewOwner.SetActive(false); Object.DestroyImmediate(previewOwner); }
                if (textOwner) { textOwner.SetActive(false); Object.DestroyImmediate(textOwner); }
                if (distributionOwner) { distributionOwner.SetActive(false); Object.DestroyImmediate(distributionOwner); }
                if (modelOwner) { modelOwner.SetActive(false); Object.DestroyImmediate(modelOwner); }
                if (previewAsset) Object.DestroyImmediate(previewAsset);
                if (textAsset) Object.DestroyImmediate(textAsset);
                if (distributionAsset) Object.DestroyImmediate(distributionAsset);
                if (modelAsset) Object.DestroyImmediate(modelAsset);
                if (debugBindings) Object.DestroyImmediate(debugBindings);
                if (modelBindings) Object.DestroyImmediate(modelBindings);
                Object.DestroyImmediate(cameraObject);
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(pixels);
                Object.DestroyImmediate(material);
                Object.DestroyImmediate(primitive);
            }
        }

        private static void VerifyDebugTransferOptIn(UnityEngine.SceneManagement.Scene scene,
            LiberaFxUnityBindingAsset bindings, byte[] package)
        {
            var owner = new GameObject("LIBERA FX debug transfer opt-in acceptance");
            UnityEngine.SceneManagement.SceneManager.MoveGameObjectToScene(owner, scene);
            var session = new LiberaFxLiveGameSession(true, owner.transform, bindings);
            try
            {
                var ordinary = Create();
                Require(Labels(scene).Length == 0 && DebugModels(scene).Length == 0,
                    "A session without a debug attachment displayed preview-only content.");
                Require(session.AttachPreviewDebugDraw() == NativeResult.Ok &&
                    Labels(scene).Length == 0 && DebugModels(scene).Length == 0,
                    "Attaching retroactively enabled debug draws on an existing instance.");
                var transferred = Create();
                Require(Labels(scene).Length == 1 && DebugModels(scene).Length == 1,
                    "The attached session did not show the newly transferred debug draws.");
                Require(session.DisconnectPreviewDebugDraw() == NativeResult.Ok &&
                    Labels(scene).Length == 0 && DebugModels(scene).Length == 0 &&
                    session.ResolveComponent(ordinary) && session.ResolveComponent(transferred),
                    "Debug detach retained draws or removed a playing instance.");
                Create();
                Require(Labels(scene).Length == 0 && DebugModels(scene).Length == 0,
                    "A transfer after detach re-enabled debug draws without opt-in.");
            }
            finally
            {
                session.ShutdownAndForceDestroy();
                Object.DestroyImmediate(owner);
            }

            SessionInstanceId Create()
            {
                Require(session.SubmitCreate(package, "debug transfer acceptance", out var request) == NativeResult.Ok,
                    "Could not queue the preview package.");
                Require(session.Process() == NativeResult.Ok, "The session could not process the queued package.");
                Require(session.TakeCompletion(request, out var completion) == NativeResult.Ok &&
                    completion.Result == NativeResult.Ok, "The session did not accept the preview package.");
                return completion.Instance;
            }
        }
    }
}
