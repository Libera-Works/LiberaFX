using System;
using System.IO;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// GPU Model Renderer in Unity: the program's Render Graph runs on the GPU and the shader SDK's
    /// gpu-model-instances kernel writes each particle slot as an instance (three affine rows and the
    /// colour); the model is drawn by procedural instancing with its own material (Libera/GPU Model
    /// Unlit), with no readback in playback. The test reads the instances back and checks: live
    /// particles have the default Render Graph's identity basis, finite positions near the emitter and
    /// a visible colour; dead slots are zero; and a camera render shows the cubes. Same contract as
    /// Unreal's Libera.Editor.GpuModel and Godot's gpu_model_smoke.gd.
    /// Fixture: dotnet run --project Tests -- --gpu-model-fixture PATH; set LIBERAFX_GPU_MODEL_FIXTURE=PATH.
    /// Run LiberaFx.Unity.Editor.LiberaGpuModelVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuModelVerification
    {
        const string Key = "LiberaGpuModelVerification.Active";
        static LiberaFxSpawnableComponent effect;
        static Camera camera;
        static int startFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-model-verification.txt");

        static LiberaGpuModelVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                var path = Environment.GetEnvironmentVariable("LIBERAFX_GPU_MODEL_FIXTURE");
                Require(Path.IsPathRooted(path ?? "") && File.Exists(path), "Set LIBERAFX_GPU_MODEL_FIXTURE.");
                camera = new GameObject("GPU model camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                var shader = Shader.Find("Libera/GPU Model Unlit");
                Require(shader != null && shader.isSupported, "The Libera/GPU Model Unlit shader is unavailable.");
                var material = new Material(shader); // Instancing off: the runtime enables it on a copy.
                var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
                var mesh = primitive.GetComponent<MeshFilter>().sharedMesh;
                UnityEngine.Object.Destroy(primitive);
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                // A model program needs no material binding and binds no texture.
                // The fixture's GPU Particle id is fresh per compile: read it from the package manifest.
                var program = System.Text.RegularExpressions.Regex.Match(System.Text.Encoding.UTF8.GetString(File.ReadAllBytes(path)),
                    @"""programs"":\[\{""nodeId"":""([0-9a-f-]{36})""");
                Require(program.Success, "The GPU model fixture has no GPU program.");
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = program.Groups[1].Value, spawnRate = 100, sizeScale = 1 } });
                Set(bindings, "renderAssets", new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube",
                    mesh = mesh, defaultMaterials = new[] { material } } });
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(path));
                var owner = new GameObject("GPU model");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            if (Time.frameCount < startFrame + 30 || effect.ElapsedTime < 0.5) return;
            EditorApplication.update -= Check;
            try
            {
                Require(string.IsNullOrEmpty(effect.LastError), "No error: " + effect.LastError);
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "One GPU runtime.");
                var data = gpu[0].ReadModelInstancesForDiagnostics(camera);
                var live = 0;
                for (var i = 0; i < data.Length / 16; ++i)
                {
                    var o = i * 16;
                    var zero = true;
                    for (var k = 0; k < 12; ++k) zero &= data[o + k] == 0;
                    if (zero) continue;
                    ++live;
                    var identity = Math.Abs(data[o] - 1) < 1e-4 && Math.Abs(data[o + 5] - 1) < 1e-4 && Math.Abs(data[o + 10] - 1) < 1e-4 &&
                        Math.Abs(data[o + 1]) < 1e-4 && Math.Abs(data[o + 2]) < 1e-4 && Math.Abs(data[o + 4]) < 1e-4 &&
                        Math.Abs(data[o + 6]) < 1e-4 && Math.Abs(data[o + 8]) < 1e-4 && Math.Abs(data[o + 9]) < 1e-4;
                    var origin = new Vector3(data[o + 3], data[o + 7], data[o + 11]);
                    var color = new Color(data[o + 12], data[o + 13], data[o + 14], data[o + 15]);
                    Require(identity, "Instance " + i + " has the identity basis.");
                    Require(float.IsFinite(origin.x) && float.IsFinite(origin.y) && float.IsFinite(origin.z) && origin.magnitude < 100,
                        "Instance " + i + " is near the emitter: " + origin);
                    Require(color.a > 0 && color.r + color.g + color.b > 0, "Instance " + i + " is coloured: " + color);
                }
                Require(live > 0 && live < data.Length / 16, "Live particles are instances (" + live + " of " + data.Length / 16 + ").");
                var coverage = Coverage();
                Require(coverage > 50, "The camera sees the GPU model cubes (" + coverage + " pixels).");
                File.WriteAllText(ResultPath, "live=" + live + " coverage=" + coverage + "\nPASS: Unity draws a GPU model with its own material\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        // Pixels a camera render shows over the black background.
        static int Coverage()
        {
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
                var count = 0;
                foreach (var pixel in pixels.GetPixels32())
                    if (pixel.r + pixel.g + pixel.b > 30) ++count;
                return count;
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                UnityEngine.Object.Destroy(pixels);
                UnityEngine.Object.Destroy(target);
            }
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
