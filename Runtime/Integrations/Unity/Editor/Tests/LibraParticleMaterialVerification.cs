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
            LiberaFxUnityBindingAsset bindings = null;
            Material gpuMaterial = null;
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
                var gpu = Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_GPU") == "1";
                var gpuPair = Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_GPU_PAIR") == "1";
                Directory.CreateDirectory("Assets/ParticleMaterialFixtures"); Directory.CreateDirectory(output);
                File.Copy(Path.Combine(directory, "TwoParticles.lfxp"), "Assets/ParticleMaterialFixtures/TwoParticles.lfxp", true);
                if (gpu)
                {
                    File.Copy(Path.Combine(directory, "GpuRendererLinked.compute"), "Assets/ParticleMaterialFixtures/GpuRendererLinked.compute", true);
                    File.Copy(Path.Combine(directory, "GpuRendererLinked.json"), "Assets/ParticleMaterialFixtures/GpuRendererLinked.json", true);
                }
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                var shaders = new[] { Resources.Load<Shader>("LiberaFxCpuParticle"), Resources.Load<Shader>("LibraProcedural"), Shader.Find("Libra/GPU Particle Billboard") };
                foreach (var shader in shaders)
                {
                    if (!shader) throw new Exception("Particle material shader is missing.");
                    if (ShaderUtil.ShaderHasError(shader)) throw new Exception(shader.name + ": " +
                        string.Join("\n", ShaderUtil.GetShaderMessages(shader).Select(message => message.message + " (" + message.file + ":" + message.line + ")")));
                }
                var package = AssetDatabase.LoadAssetAtPath<LiberaFxSpawnableAsset>("Assets/ParticleMaterialFixtures/TwoParticles.lfxp");
                if (gpu)
                {
                    bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                    gpuMaterial = new Material(Shader.Find("Libra/GPU Particle Billboard")) { enableInstancing = true };
                    var data = new SerializedObject(bindings);
                    var programs = data.FindProperty("gpuPrograms"); programs.arraySize = 1;
                    var entry = programs.GetArrayElementAtIndex(0);
                    entry.FindPropertyRelative("nodeId").stringValue = File.ReadAllText(Path.Combine(directory, "GpuRendererLinked.node.txt")).Trim();
                    entry.FindPropertyRelative("computeShader").objectReferenceValue = AssetDatabase.LoadAssetAtPath<ComputeShader>("Assets/ParticleMaterialFixtures/GpuRendererLinked.compute");
                    entry.FindPropertyRelative("metadata").objectReferenceValue = AssetDatabase.LoadAssetAtPath<TextAsset>("Assets/ParticleMaterialFixtures/GpuRendererLinked.json");
                    entry.FindPropertyRelative("billboardMaterial").objectReferenceValue = gpuMaterial;
                    entry.FindPropertyRelative("spawnRate").floatValue = 0;
                    entry.FindPropertyRelative("sizeScale").floatValue = 1;
                    entry.FindPropertyRelative("rendererMaterialIdentity").stringValue = "builtin:unlit-alpha";
                    var textures = entry.FindPropertyRelative("textures"); textures.arraySize = 1;
                    textures.GetArrayElementAtIndex(0).FindPropertyRelative("resourceId").stringValue = "billboardTexture";
                    textures.GetArrayElementAtIndex(0).FindPropertyRelative("texture").objectReferenceValue = Texture2D.whiteTexture;
                    data.ApplyModifiedPropertiesWithoutUndo();
                }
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
                if (player.ConfigureForSession(package, bindings, true) != NativeResult.Ok) throw new Exception("Particle configure failed.");
                owner.SetActive(true);
                if (player.Play() != NativeResult.Ok || player.AdvancePreview(.1) != NativeResult.Ok) throw new Exception(player.LastError);
                await NextFrame();
                var gpuRuntime = gpu ? owner.GetComponentInChildren<LibraGpuParticleRuntime>(true) : null;
                if (gpu && !gpuRuntime) throw new Exception("GPU render runtime was not created.");
                var beforeDraw = gpu ? gpuRuntime.DrawCount : player.RenderStatistics.drawCalls;
                Capture(camera, target, image);
                var afterDraw = gpu ? gpuRuntime.DrawCount : player.RenderStatistics.drawCalls;
                if (afterDraw - beforeDraw != 1) throw new Exception("Expected one particle batch submission.");
                double left = 0, right = 0;
                var pixels = image.GetPixels32();
                for (var y = 0; y < 256; ++y)
                    for (var x = 0; x < 256; ++x)
                        if (x < 128) left += pixels[y * 256 + x].r; else right += pixels[y * 256 + x].r;
                File.WriteAllBytes(Path.Combine(output, "particle-material.png"), image.EncodeToPNG());
                if (gpu && !gpuPair)
                {
                    var center = pixels[128 * 256 + 128].r;
                    if (center < 20 || center > 240) throw new Exception($"GPU Custom2 mapping did not reach the fragment: {center}.");
                }
                else if (Math.Min(left, right) < 100 || Math.Max(left, right) < Math.Min(left, right) * 2) throw new Exception($"Named particle values were not distinct: {left}, {right}; draws={player.RenderStatistics.drawCalls}, submissions={player.RenderStatistics.activeSubmissions}.");
                player.Stop(); await NextFrame(); Capture(camera, target, image);
                if (image.GetPixels32().Any(c => c.r > 2 || c.g > 2 || c.b > 2)) throw new Exception("Stop left visible particles.");
                File.WriteAllText(Path.Combine(output, "proof.txt"), $"PASS: one {(gpu ? "GPU" : "CPU")} batch through the camera submission callback, {(gpu && !gpuPair ? "mapped Custom2" : "distinct particle values")}, real {SystemInfo.graphicsDeviceType}, stop disappearance.\n");
            }
            catch (Exception error) { Debug.LogException(error); exit = 1; }
            finally
            {
                RenderTexture.active = null;
                if (owner) UnityEngine.Object.DestroyImmediate(owner);
                if (cameraObject) UnityEngine.Object.DestroyImmediate(cameraObject);
                if (target) { target.Release(); UnityEngine.Object.DestroyImmediate(target); }
                if (image) UnityEngine.Object.DestroyImmediate(image);
                if (gpuMaterial) UnityEngine.Object.DestroyImmediate(gpuMaterial);
                if (bindings) UnityEngine.Object.DestroyImmediate(bindings);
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
