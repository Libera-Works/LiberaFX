using System;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // Direct Draw with a CPU Model Renderer: one cube at the Draw Matrix, tinted by its Render Graph color.
    // Fixture: CommentImageSmokeTests --direct-draw-fixture PATH model; LIBERAFX_DIRECT_MODEL_FIXTURE=PATH.
    public static class LiberaDirectModelVerification
    {
        public static void Run()
        {
            Exception failure = null;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("Direct Draw model FAILED: " + failure);
            else Debug.Log("PASS: Unity draws a Direct Draw model");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        private static void Verify()
        {
            var path = Environment.GetEnvironmentVariable("LIBERAFX_DIRECT_MODEL_FIXTURE");
            Require(Path.IsPathRooted(path ?? "") && File.Exists(path), "Supply LIBERAFX_DIRECT_MODEL_FIXTURE.");
            var shader = Shader.Find("Unlit/Color");
            Require(shader, "The built-in Unlit/Color shader is unavailable.");
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var material = new Material(shader) { color = Color.white };
            var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = primitive.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(primitive);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var serialized = new SerializedObject(bindings);
            var assets = serialized.FindProperty("renderAssets");
            assets.arraySize = 1;
            var model = assets.GetArrayElementAtIndex(0);
            model.FindPropertyRelative("assetIdentity").stringValue = "/Engine/BasicShapes/Cube.Cube";
            model.FindPropertyRelative("mesh").objectReferenceValue = mesh;
            var defaults = model.FindPropertyRelative("defaultMaterials");
            defaults.arraySize = 1;
            defaults.GetArrayElementAtIndex(0).objectReferenceValue = material;
            // No tint property: a particle model's color is the _LiberaCustomData instance property.
            serialized.ApplyModifiedPropertiesWithoutUndo();
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            package.SetPackageBytes(File.ReadAllBytes(path));
            var owner = new GameObject("Direct Draw model");
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxEffect>();
            serialized = new SerializedObject(component);
            serialized.FindProperty("package").objectReferenceValue = package;
            serialized.FindProperty("engineBindings").objectReferenceValue = bindings;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            owner.SetActive(true);
            Require(component.Play() == NativeResult.Ok, "Direct Draw model failed to play: " + component.LastError);
            Require(component.RenderStatistics.activeSubmissions == 1,
                "Expected one model submission, got " + component.RenderStatistics.activeSubmissions);
            var cameraObject = new GameObject("Main Camera") { tag = "MainCamera" };
            var camera = cameraObject.AddComponent<Camera>();
            // The fixture's Draw Matrix moves the cube to (1, 2, 3).
            var cube = new Vector3(1, 2, 3);
            cameraObject.transform.position = cube + new Vector3(3, 2, -4);
            cameraObject.transform.LookAt(cube);
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            var target = new RenderTexture(128, 128, 24);
            var pixels = new Texture2D(128, 128, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, 128, 128), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, "pixels");
                var center = pixels.GetPixel(64, 64);
                var corner = pixels.GetPixel(2, 2);
                Require(center.r > 0.9f && center.g > 0.9f && center.b > 0.9f, "The cube is not drawn white at the centre: " + center);
                Require(corner.r < 0.1f, "The cube covers the whole view: " + corner);
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                Object.DestroyImmediate(pixels);
                Object.DestroyImmediate(target);
                component.Stop();
            }
            cameraObject.transform.SetPositionAndRotation(new Vector3(0, 1, -10), Quaternion.identity);
            camera.orthographic = true;
            camera.orthographicSize = 3;
            Require(component.RenderStatistics.activeSubmissions == 0, "Stopping the effect retained its model submissions.");
            VerifyShrink(bindings, camera, Path.Combine(Path.GetDirectoryName(path), "direct-shrink.lfxp"));
        }

        // Every renderer with a Draw Matrix whose scale (or one axis of it) falls to 0 in the first second: the effect
        // goes on, and the scale sizes the sprites (at x = -4; the second one's Y axis shrinks). Fixture: --direct-draw-fixture direct-shrink.lfxp shrink, beside the model fixture.
        private static void VerifyShrink(LiberaFxUnityBindingAsset bindings, Camera camera, string path)
        {
            Require(File.Exists(path), "direct-shrink.lfxp is missing beside the model fixture.");
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            package.SetPackageBytes(File.ReadAllBytes(path));
            var owner = new GameObject("Shrinking Direct Draws");
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxEffect>();
            Require(component.ConfigureForSession(package, bindings, true) == NativeResult.Ok, "The shrinking package is refused."); // true: AdvancePreview moves the time
            owner.SetActive(true);
            Require(component.Play() == NativeResult.Ok, "The shrinking Direct Draws failed to play: " + component.LastError);
            var target = new RenderTexture(400, 240, 24); // 40 pixels a metre
            var pixels = new Texture2D(400, 240, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            camera.targetTexture = target;
            try
            {
                for (var frame = 1; frame <= 75; ++frame)
                {
                    Require(component.AdvancePreview(frame / 30d) == NativeResult.Ok && string.IsNullOrEmpty(component.LastError),
                        "The shrinking Direct Draws stopped at " + frame / 30d + " s: " + component.LastError);
                    if (frame != 2 && frame != 15 && frame != 75) continue;
                    camera.Render();
                    RenderTexture.active = target;
                    pixels.ReadPixels(new Rect(0, 0, 400, 240), 0, 0);
                    pixels.Apply();
                    LiberaTestCapture.Save(pixels, "shrink " + frame);
                    bool Lit(float x, float y)
                    {
                        var at = camera.WorldToScreenPoint(new Vector3(x, y, 0));
                        return pixels.GetPixel((int)at.x, (int)at.y).g > 0.1f;
                    }
                    Require(Lit(-4, 0) == (frame < 75), "The shrinking sprite at frame " + frame);
                    Require(Lit(-3.65f, 0) == (frame < 15), "The shrinking sprite, 0.35 m beside its middle, at frame " + frame);
                    Require(Lit(-4, 2) == (frame < 75), "The flattening sprite at frame " + frame);
                    // #368: Time in the Render Graph: a sprite that grows by 1 m a second to 1 m, and one in a Spawnable
                    // that starts at 2.2 s and grows with its own time.
                    Require(Lit(2.15f, 1) == (frame > 2) && Lit(2.35f, 1) == (frame == 75), "The growing sprite at frame " + frame);
                    Require(Lit(2.05f, 3) == (frame == 75) && !Lit(2.35f, 3), "The sprite of the late Spawnable at frame " + frame);
                }
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                Object.DestroyImmediate(pixels);
                Object.DestroyImmediate(target);
            }
            component.Stop();
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
