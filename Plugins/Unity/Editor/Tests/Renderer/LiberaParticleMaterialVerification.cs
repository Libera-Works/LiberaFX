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
    public static class LiberaParticleMaterialVerification
    {
        // The fixtures of ParticleMaterialTests and ParticleMaterialBindingTests, as in Godot's particle_material_smoke: named values
        // in one CPU batch, the sprite flipbook (sprite-materials.md), a GPU Custom value on one particle, twenty named GPU values,
        // and GPU values of four types with one that nothing writes (it reads 0).
        private static readonly string[] Packages = { "TwoParticles", "SpriteFlipbook", "GpuRendererLinked", "GpuDynamic", "GpuTyped" };

        public static async void Run()
        {
            var exit = 0;
            GameObject cameraObject = null;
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
                foreach (var name in Packages) File.Copy(Path.Combine(directory, name + ".lfxp"), "Assets/ParticleMaterialFixtures/" + name + ".lfxp", true);
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                var shaders = new[] { Resources.Load<Shader>("LiberaSprite"), Resources.Load<Shader>("LiberaProcedural") };
                foreach (var shader in shaders)
                {
                    if (!shader) throw new Exception("Particle material shader is missing.");
                    if (ShaderUtil.ShaderHasError(shader)) throw new Exception(shader.name + ": " +
                        string.Join("\n", ShaderUtil.GetShaderMessages(shader).Select(message => message.message + " (" + message.file + ":" + message.line + ")")));
                }
                scene = EditorSceneManager.NewPreviewScene();
                cameraObject = new GameObject("Particle material camera") { tag = "MainCamera" };
                SceneManager.MoveGameObjectToScene(cameraObject, scene);
                var camera = cameraObject.AddComponent<Camera>(); camera.transform.position = new Vector3(0, 0, 4); camera.transform.LookAt(Vector3.zero);
                camera.scene = scene;
                camera.orthographic = true; camera.orthographicSize = 2; camera.clearFlags = CameraClearFlags.SolidColor; camera.backgroundColor = Color.black;
                target = new RenderTexture(256, 256, 24); target.Create(); camera.targetTexture = target;
                image = new Texture2D(256, 256, TextureFormat.RGBA32, false);
                var proof = "";
                foreach (var name in Packages)
                {
                    var seconds = EditorApplication.timeSinceStartup;
                    proof += await Verify(name, directory, output, scene, camera, target, image) + $" ({EditorApplication.timeSinceStartup - seconds:F2} s)\n";
                }
                File.WriteAllText(Path.Combine(output, "proof.txt"), proof + $"PASS: particle materials on real {SystemInfo.graphicsDeviceType}.\n");
            }
            catch (Exception error) { Debug.LogException(error); exit = 1; }
            finally
            {
                RenderTexture.active = null;
                if (cameraObject) UnityEngine.Object.DestroyImmediate(cameraObject);
                if (target) { target.Release(); UnityEngine.Object.DestroyImmediate(target); }
                if (image) UnityEngine.Object.DestroyImmediate(image);
                if (scene.IsValid()) EditorSceneManager.ClosePreviewScene(scene);
                fallbackSetter?.Invoke(null, new object[] { previousFallback });
                EditorApplication.Exit(exit);
            }
        }

        // Plays one package through the camera, and returns what it proved.
        private static async Task<string> Verify(string name, string directory, string output, Scene scene, Camera camera, RenderTexture target, Texture2D image)
        {
            var gpu = name.StartsWith("Gpu", StringComparison.Ordinal);
            var single = name == "GpuRendererLinked";
            GameObject owner = null;
            LiberaFxUnityBindingAsset bindings = null;
            try
            {
                var package = AssetDatabase.LoadAssetAtPath<LiberaFxSpawnableAsset>("Assets/ParticleMaterialFixtures/" + name + ".lfxp");
                if (gpu)
                {
                    bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                    var data = new SerializedObject(bindings);
                    var programs = data.FindProperty("gpuPrograms"); programs.arraySize = 1;
                    var entry = programs.GetArrayElementAtIndex(0);
                    entry.FindPropertyRelative("nodeId").stringValue = File.ReadAllText(Path.Combine(directory, name + ".node.txt")).Trim();
                    entry.FindPropertyRelative("spawnRate").floatValue = 0;
                    entry.FindPropertyRelative("sizeScale").floatValue = 1;
                    entry.FindPropertyRelative("textures").arraySize = 0;
                    data.ApplyModifiedPropertiesWithoutUndo();
                }
                owner = new GameObject(name); owner.SetActive(false);
                SceneManager.MoveGameObjectToScene(owner, scene);
                var player = owner.AddComponent<LiberaFxSpawnableComponent>();
                if (player.ConfigureForSession(package, bindings, true) != NativeResult.Ok) throw new Exception(name + ": configure failed: " + player.LastError);
                owner.SetActive(true);
                if (player.Play() != NativeResult.Ok || player.AdvancePreview(.1) != NativeResult.Ok) throw new Exception(player.LastError);
                await NextFrame();
                var gpuRuntime = gpu ? owner.GetComponentInChildren<LiberaGpuParticleRuntime>(true) : null;
                if (gpu && !gpuRuntime) throw new Exception(name + ": GPU render runtime was not created.");
                var beforeDraw = gpu ? gpuRuntime.DrawCount : player.RenderStatistics.drawCalls;
                Capture(camera, target, image, name);
                var afterDraw = gpu ? gpuRuntime.DrawCount : player.RenderStatistics.drawCalls;
                if (afterDraw - beforeDraw != 1) throw new Exception($"{name}: expected one particle batch submission, not {afterDraw - beforeDraw}.");
                if (name == "SpriteFlipbook") // color = (current cell u, frame count * 0.25, 0.25, 1), the right cell after 1 s
                {
                    if (player.AdvancePreview(.4) != NativeResult.Ok) throw new Exception(player.LastError);
                    await NextFrame(); Capture(camera, target, image, name);
                    var first = image.GetPixels32()[128 * 256 + 128];
                    if (player.AdvancePreview(1.0) != NativeResult.Ok) throw new Exception(player.LastError);
                    await NextFrame(); Capture(camera, target, image, name);
                    var second = image.GetPixels32()[128 * 256 + 128];
                    File.WriteAllBytes(Path.Combine(output, "sprite-flipbook-material.png"), image.EncodeToPNG());
                    if (first.r < 10 || second.r < first.r + 50) throw new Exception($"The material did not follow the flipbook cell: {first} then {second}.");
                    if (first.g < 25 || Math.Abs(first.g - second.g) > 12) throw new Exception($"Sprite Time frame count did not reach the material: {first}, {second}.");
                    return $"{name}: cell u {first.r} -> {second.r}, frame count channel {first.g}";
                }
                double left = 0, right = 0;
                var pixels = image.GetPixels32();
                for (var y = 0; y < 256; ++y)
                    for (var x = 0; x < 256; ++x)
                        if (x < 128) left += pixels[y * 256 + x].r; else right += pixels[y * 256 + x].r;
                File.WriteAllBytes(Path.Combine(output, name + ".png"), image.EncodeToPNG());
                var center = pixels[128 * 256 + 128].r;
                if (single)
                {
                    if (center < 20 || center > 240) throw new Exception($"GPU Custom2 mapping did not reach the fragment: {center}.");
                }
                else if (Math.Min(left, right) < 100 || Math.Max(left, right) < Math.Min(left, right) * 2) throw new Exception($"{name}: named particle values were not distinct: {left}, {right}; draws={player.RenderStatistics.drawCalls}, submissions={player.RenderStatistics.activeSubmissions}.");
                player.Stop(); await NextFrame(); Capture(camera, target, image, name);
                if (image.GetPixels32().Any(c => c.r > 2 || c.g > 2 || c.b > 2)) throw new Exception(name + ": Stop left visible particles.");
                return $"{name}: one {(gpu ? "GPU" : "CPU")} batch through the camera submission callback, " +
                    (single ? $"mapped Custom2 {center}" : $"distinct particle values {left} and {right}") + ", nothing left after Stop";
            }
            finally
            {
                RenderTexture.active = null;
                if (owner) UnityEngine.Object.DestroyImmediate(owner);
                if (bindings) UnityEngine.Object.DestroyImmediate(bindings);
            }
        }
        private static Task NextFrame()
        {
            var source = new TaskCompletionSource<bool>(); EditorApplication.delayCall += () => source.SetResult(true); return source.Task;
        }
        private static void Capture(Camera camera, RenderTexture target, Texture2D image, string name)
        {
            camera.Render(); RenderTexture.active = target;
            image.ReadPixels(new Rect(0, 0, 256, 256), 0, 0); image.Apply(); RenderTexture.active = null;
            LiberaTestCapture.Save(image, name);
        }
    }
}
