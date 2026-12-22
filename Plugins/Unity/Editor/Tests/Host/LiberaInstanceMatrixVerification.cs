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
    /// #262 (docs/design/instance-matrix.md): each Spawnable instance measures LOD at its Instance Matrix position, never
    /// at the owner. Fixture: CommentImageSmokeTests --draw-order-fixtures DIR (DrawOrderTests.InstanceMatrix.cs);
    /// LIBERAFX_DRAW_ORDER_FIXTURES=DIR. instance-lod.lfxp: two instances drawn only nearer than 20 m: red "Here" (pin
    /// unconnected: identity, the effect's world origin) and green "There" (pin wired to effect (3, 0, 30)). The owner
    /// stands far from both, so with owner-based LOD neither would draw. A camera 5 m from the origin sees red and no
    /// green; one 5 m from There sees green. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaInstanceMatrixVerification
    {
        const int Width = 320, Height = 240, MinimumPixels = 20;
        static readonly List<string> failures = new List<string>();

        public static void Run()
        {
            Exception failure = null;
            var tier = LiberaFxQuality.Tier;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            finally { LiberaFxQuality.Tier = tier; }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("Instance matrix FAILED: " + failure);
            else Debug.Log("PASS: Unity measures each Spawnable instance's LOD at its Instance Matrix position");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static void Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
            var path = Path.Combine(directory, "instance-lod.lfxp");
            Require(File.Exists(path), "Missing fixture " + path);

            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            LiberaFxLodViews.Reset();
            LiberaFxQuality.Tier = 2;
            // Unity's basis is the effect's (x, y, z), 1 unit per metre: There stands at (3, 0, 30).
            var here = MakeCamera("Here Camera", new Vector3(0, 0, -5), Vector3.zero);
            here.gameObject.tag = "MainCamera";
            var there = MakeCamera("There Camera", new Vector3(3, 0, 25), new Vector3(3, 0, 30));
            var copy = Play("Instance LOD", File.ReadAllBytes(path), new Vector3(-8, 3, 60));
            var artifacts = Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_MATRIX_ARTIFACTS");
            var time = 5 / 60d;
            for (var frame = 0; frame < 3; ++frame)
            {
                Require(copy.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + copy.LastError);
                Object.DestroyImmediate(Capture(here));
                Object.DestroyImmediate(Capture(there));
            }
            var hereImage = Capture(here);
            var thereImage = Capture(there);
            var (red, green) = Count(hereImage);
            var (thereRed, thereGreen) = Count(thereImage);
            Debug.Log($"OBS: here red {red} green {green}; there red {thereRed} green {thereGreen}");
            Check(red > MinimumPixels && green == 0, $"5 m from the origin: Here (identity) draws, There does not (red {red} green {green}).");
            Check(thereGreen > MinimumPixels, $"5 m from There: There draws at its Instance Matrix position (green {thereGreen}).");
            if (!string.IsNullOrEmpty(artifacts))
            {
                Directory.CreateDirectory(artifacts);
                File.WriteAllBytes(Path.Combine(artifacts, "here.png"), hereImage.EncodeToPNG());
                File.WriteAllBytes(Path.Combine(artifacts, "there.png"), thereImage.EncodeToPNG());
            }
            Object.DestroyImmediate(hereImage);
            Object.DestroyImmediate(thereImage);
            copy.Stop();
            Object.DestroyImmediate(copy.gameObject);
        }

        static Camera MakeCamera(string name, Vector3 position, Vector3 target)
        {
            var camera = new GameObject(name).AddComponent<Camera>();
            camera.fieldOfView = 60;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 100;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.aspect = (float)Width / Height;
            camera.transform.position = position;
            camera.transform.LookAt(target);
            return camera;
        }

        static LiberaFxSpawnableComponent Play(string name, byte[] package, Vector3 ownerPosition)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(package);
            var gameObject = new GameObject(name);
            gameObject.transform.position = ownerPosition;
            gameObject.SetActive(false);
            var component = gameObject.AddComponent<LiberaFxSpawnableComponent>();
            Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, name + ": configuration failed: " + component.LastError);
            gameObject.SetActive(true);
            Require(component.Play() == NativeResult.Ok, name + " does not play: " + component.LastError);
            for (var frame = 1; frame <= 3; ++frame)
                Require(component.AdvancePreview(frame / 60d) == NativeResult.Ok, name + ": advance failed: " + component.LastError);
            return component;
        }

        static (int red, int green) Count(Texture2D image)
        {
            int red = 0, green = 0;
            foreach (var pixel in image.GetPixels())
            {
                if (pixel.r > 0.5f && pixel.g < 0.25f && pixel.b < 0.25f) red++;
                else if (pixel.r < 0.25f && pixel.g > 0.5f && pixel.b < 0.25f) green++;
            }
            return (red, green);
        }

        static Texture2D Capture(Camera camera)
        {
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 };
            var image = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                if (GraphicsSettings.currentRenderPipeline != null)
                {
                    var request = new RenderPipeline.StandardRequest { destination = target };
                    Require(RenderPipeline.SupportsRenderRequest(camera, request), "The pipeline does not take a standard render request.");
                    RenderPipeline.SubmitRenderRequest(camera, request);
                }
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
                return image;
            }
            finally
            {
                RenderTexture.active = previous;
                Object.DestroyImmediate(target);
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
