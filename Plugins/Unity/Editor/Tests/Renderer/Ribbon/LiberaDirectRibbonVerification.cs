using System;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // Direct Draw with a Ribbon card: a two-point Ribbon Point List, (0,0,0) to (1,0,0), placed by the
    // ribbon's Render Graph with the Draw Matrix (translation (1, 2, 3)).
    // Fixture: CommentImageSmokeTests --direct-draw-fixture PATH ribbon; LIBERAFX_DIRECT_RIBBON_FIXTURE=PATH.
    public static class LiberaDirectRibbonVerification
    {
        public static void Run()
        {
            Exception failure = null;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("Direct Draw ribbon FAILED: " + failure);
            else Debug.Log("PASS: Unity draws a Direct Draw ribbon placed by its Render Graph");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        private static void Verify()
        {
            var path = Environment.GetEnvironmentVariable("LIBERAFX_DIRECT_RIBBON_FIXTURE");
            Require(Path.IsPathRooted(path ?? "") && File.Exists(path), "Supply LIBERAFX_DIRECT_RIBBON_FIXTURE.");
            var shader = Shader.Find("Hidden/LiberaFx/Verification/VertexColor");
            Require(shader, "The vertex colour verification shader is unavailable.");
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var serialized = new SerializedObject(bindings);
            var assets = serialized.FindProperty("renderAssets");
            assets.arraySize = 1;
            var ribbon = assets.GetArrayElementAtIndex(0);
            ribbon.FindPropertyRelative("assetIdentity").stringValue = "/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture";
            ribbon.FindPropertyRelative("texture").objectReferenceValue = Texture2D.whiteTexture;
            var defaults = ribbon.FindPropertyRelative("defaultMaterials");
            defaults.arraySize = 1;
            defaults.GetArrayElementAtIndex(0).objectReferenceValue = new Material(shader);
            serialized.ApplyModifiedPropertiesWithoutUndo();
            var package = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            package.SetPackageBytes(File.ReadAllBytes(path));
            var owner = new GameObject("Direct Draw ribbon");
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxSpawnableComponent>();
            serialized = new SerializedObject(component);
            serialized.FindProperty("effect").objectReferenceValue = package;
            serialized.FindProperty("engineBindings").objectReferenceValue = bindings;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            owner.SetActive(true);
            Require(component.Play() == NativeResult.Ok, "Direct Draw ribbon failed to play: " + component.LastError);
            Require(component.RenderStatistics.activeSubmissions == 1 && string.IsNullOrEmpty(component.LastError),
                "Expected one ribbon submission, got " + component.RenderStatistics.activeSubmissions + ": " + component.LastError);
            var cameraObject = new GameObject("Main Camera") { tag = "MainCamera" };
            var camera = cameraObject.AddComponent<Camera>();
            // The ribbon spans x 1..2 and z 2.5..3.5 (width 1 across the fixed up (0, 1, 0)) on the plane y = 2.
            var center = new Vector3(1.5f, 2, 3);
            cameraObject.transform.position = center + new Vector3(0, 3, 0);
            cameraObject.transform.LookAt(center, Vector3.forward);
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
                var middle = pixels.GetPixel(64, 64);
                var corner = pixels.GetPixel(2, 2);
                Require(middle.r > 0.9f && middle.g > 0.9f && middle.b > 0.9f, "The ribbon is not drawn at (1.5, 2, 3): " + middle);
                Require(corner.r < 0.1f, "The ribbon covers the whole view: " + corner);
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                Object.DestroyImmediate(pixels);
                Object.DestroyImmediate(target);
                component.Stop();
            }
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
