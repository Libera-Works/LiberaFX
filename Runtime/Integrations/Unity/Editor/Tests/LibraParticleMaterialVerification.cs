using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading.Tasks;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    public static class LibraParticleMaterialVerification
    {
        public static async void Run()
        {
            var exit = 0;
            GameObject owner = null, cameraObject = null;
            RenderTexture target = null; Texture2D image = null;
            var scene = default(Scene);
            MethodInfo fallbackSetter = null;
            bool previousFallback = false;
            try
            {
                await NextFrame();
                await NextFrame();
                var graphicsMethods = typeof(GraphicsSettings).GetMethods(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static);
                fallbackSetter = graphicsMethods.FirstOrDefault(m => m.Name == "SetBuiltInRenderPipelineFallbackEnabled");
                var fallbackGetter = graphicsMethods.FirstOrDefault(m => m.Name == "GetBuiltInRenderPipelineFallbackEnabled");
                if (fallbackSetter != null && fallbackGetter != null)
                {
                    previousFallback = (bool)fallbackGetter.Invoke(null, null);
                    fallbackSetter.Invoke(null, new object[] { true });
                }
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_FIXTURES");
                var output = Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_OUTPUT");
                Directory.CreateDirectory("Assets/ParticleMaterialFixtures"); Directory.CreateDirectory(output);
                File.Copy(Path.Combine(directory, "TwoParticles.lfxp"), "Assets/ParticleMaterialFixtures/TwoParticles.lfxp", true);
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                var shaders = new[] { Resources.Load<Shader>("LiberaFxCpuParticle"), Resources.Load<Shader>("LibraProcedural"), Shader.Find("Libra/GPU Particle Billboard") };
                if (shaders.Any(s => !s || ShaderUtil.ShaderHasError(s))) throw new Exception("Particle material shader compilation failed.");
                var package = AssetDatabase.LoadAssetAtPath<LiberaFxSpawnableAsset>("Assets/ParticleMaterialFixtures/TwoParticles.lfxp");
                scene = EditorSceneManager.NewPreviewScene();
                cameraObject = new GameObject("Particle material camera") { tag = "MainCamera" };
                SceneManager.MoveGameObjectToScene(cameraObject, scene);
                var camera = cameraObject.AddComponent<Camera>(); camera.transform.position = new Vector3(0, 0, 4); camera.transform.LookAt(Vector3.zero);
                camera.scene = scene;
                camera.orthographic = true; camera.orthographicSize = 2; camera.clearFlags = CameraClearFlags.SolidColor; camera.backgroundColor = Color.black;
                target = new RenderTexture(256, 256, 24); target.Create(); camera.targetTexture = target;
                image = new Texture2D(256, 256, TextureFormat.RGBA32, false);
                owner = new GameObject("Two particle material values"); owner.SetActive(false);
                SceneManager.MoveGameObjectToScene(owner, scene);
                var player = owner.AddComponent<LiberaFxSpawnableComponent>();
                if (player.ConfigureForSession(package, null, true) != NativeResult.Ok) throw new Exception("Particle configure failed.");
                owner.SetActive(true);
                if (player.Play() != NativeResult.Ok || player.AdvancePreview(.1) != NativeResult.Ok) throw new Exception(player.LastError);
                await NextFrame();
                var beforeDraw = player.RenderStatistics.drawCalls;
                Capture(camera, target, image);
                if (player.RenderStatistics.drawCalls - beforeDraw != 1) throw new Exception("Expected one particle batch submission.");
                double left = 0, right = 0;
                var pixels = image.GetPixels32();
                for (var y = 0; y < 256; ++y)
                    for (var x = 0; x < 256; ++x)
                        if (x < 128) left += pixels[y * 256 + x].r; else right += pixels[y * 256 + x].r;
                File.WriteAllBytes(Path.Combine(output, "particle-material.png"), image.EncodeToPNG());
                if (Math.Min(left, right) < 100 || Math.Max(left, right) < Math.Min(left, right) * 2) throw new Exception($"Named particle values were not distinct: {left}, {right}; draws={player.RenderStatistics.drawCalls}, submissions={player.RenderStatistics.activeSubmissions}.");
                player.Stop(); await NextFrame(); Capture(camera, target, image);
                if (image.GetPixels32().Any(c => c.r > 2 || c.g > 2 || c.b > 2)) throw new Exception("Stop left visible particles.");
                File.WriteAllText(Path.Combine(output, "proof.txt"), $"PASS: one CPU batch through the camera submission callback, distinct named particle values, real {SystemInfo.graphicsDeviceType}, stop disappearance.\n");
            }
            catch (Exception error) { Debug.LogException(error); exit = 1; }
            finally
            {
                RenderTexture.active = null;
                if (owner) UnityEngine.Object.DestroyImmediate(owner);
                if (cameraObject) UnityEngine.Object.DestroyImmediate(cameraObject);
                if (target) { target.Release(); UnityEngine.Object.DestroyImmediate(target); }
                if (image) UnityEngine.Object.DestroyImmediate(image);
                if (scene.IsValid()) EditorSceneManager.ClosePreviewScene(scene);
                fallbackSetter?.Invoke(null, new object[] { previousFallback });
                EditorApplication.Exit(exit);
            }
        }
        private static Task NextFrame()
        {
            var source = new TaskCompletionSource<bool>(); EditorApplication.delayCall += () => source.SetResult(true); return source.Task;
        }
        private static void Capture(Camera camera, RenderTexture target, Texture2D image)
        {
            camera.Render(); RenderTexture.active = target;
            image.ReadPixels(new Rect(0, 0, 256, 256), 0, 0); image.Apply(); RenderTexture.active = null;
        }
    }
}
