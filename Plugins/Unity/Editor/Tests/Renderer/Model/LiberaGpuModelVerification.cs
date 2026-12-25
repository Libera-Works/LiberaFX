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
    /// RunDrivenMaterial (#122): the GPU model's Material pin (Engine Material builtin:unlit-color) has its Color
    /// driven by the graph, (frac(Time), 0.25, 0.5, 1). It reads the slot's property block at two effect times and
    /// checks the value follows the graph every frame. Fixture: --driven-model-material-fixture PATH; set
    /// LIBERAFX_DRIVEN_GPU_MODEL_FIXTURE=PATH.
    /// RunProceduralModel (#181): the same checks with a Procedural Model on the Model pin (no mesh binding): the scope's
    /// mesh is drawn by the Libera/Procedural GPU Model shader. Fixture: --gpu-procedural-model-fixture PATH; set
    /// LIBERAFX_GPU_PROCEDURAL_MODEL_FIXTURE=PATH. RunProceduralModelDirect3D12: the same on
    /// Direct3D 12, which skips a draw with a buffer that nobody bound.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuModelVerification
    {
        const string Key = "LiberaGpuModelVerification.Active";
        const string DrivenKey = "LiberaGpuModelVerification.Driven";
        const string ProceduralKey = "LiberaGpuModelVerification.Procedural";
        static LiberaFxEffect effect;
        static Camera camera;
        static int startFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-model-verification.txt");

        static LiberaGpuModelVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run() => Start(false);

        public static void RunDrivenMaterial() => Start(true);

        public static void RunProceduralModel() => Start(false, true);

        public static void RunProceduralModelDirect3D12() => Start(false, true);

        static void Start(bool driven, bool procedural = false)
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            SessionState.SetBool(DrivenKey, driven);
            SessionState.SetBool(ProceduralKey, procedural);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            if (SessionState.GetBool(DrivenKey, false))
            {
                StartDriven();
                return;
            }
            try
            {
                var procedural = SessionState.GetBool(ProceduralKey, false);
                var variable = procedural ? "LIBERAFX_GPU_PROCEDURAL_MODEL_FIXTURE" : "LIBERAFX_GPU_MODEL_FIXTURE";
                var path = Environment.GetEnvironmentVariable(variable);
                Require(Path.IsPathRooted(path ?? "") && File.Exists(path), "Set " + variable + ".");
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
                // A Procedural Model needs no binding: its mesh comes from the effect's scope.
                if (!procedural)
                    Set(bindings, "renderAssets", new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube",
                        mesh = mesh, defaultMaterials = new[] { material } } });
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(path));
                var owner = new GameObject("GPU model");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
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
            if (Time.frameCount < startFrame + 30 || effect.EffectTime < 0.5) return;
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

        // #122: plays the driven-material fixture with builtin:unlit-color bound to Libera/GPU Model Unlit (Color -> _Color).
        static void StartDriven()
        {
            try
            {
                var path = Environment.GetEnvironmentVariable("LIBERAFX_DRIVEN_GPU_MODEL_FIXTURE");
                Require(Path.IsPathRooted(path ?? "") && File.Exists(path), "Set LIBERAFX_DRIVEN_GPU_MODEL_FIXTURE.");
                Time.captureDeltaTime = 1f / 60;
                var shader = Shader.Find("Libera/GPU Model Unlit");
                Require(shader != null && shader.isSupported, "The Libera/GPU Model Unlit shader is unavailable.");
                var modelDefault = new Material(shader);
                var engineMaterial = new Material(shader) { color = Color.white };
                var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
                var mesh = primitive.GetComponent<MeshFilter>().sharedMesh;
                UnityEngine.Object.Destroy(primitive);
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var program = System.Text.RegularExpressions.Regex.Match(System.Text.Encoding.UTF8.GetString(File.ReadAllBytes(path)),
                    @"""programs"":\[\{""nodeId"":""([0-9a-f-]{36})""");
                Require(program.Success, "The driven GPU model fixture has no GPU program.");
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = program.Groups[1].Value, spawnRate = 100, sizeScale = 1 } });
                Set(bindings, "renderAssets", new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube",
                    mesh = mesh, defaultMaterials = new[] { modelDefault } } });
                Set(bindings, "materials", new[] { new LiberaFxUnityMaterialBinding { assetIdentity = "builtin:unlit-color",
                    material = engineMaterial, tintPropertyName = "_Color",
                    parameterMappings = new[] { new LiberaFxUnityMaterialPropertyBinding { authoredName = "Color", unityPropertyName = "_Color" } } } });
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(path));
                var owner = new GameObject("Driven GPU model");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                drivenSamples = 0;
                EditorApplication.update += CheckDriven;
            }
            catch (Exception error) { Finish(error); }
        }

        static int drivenSamples;
        static double firstTime;
        static Vector4 firstColor;

        // Two samples, at effect times 0.3+ and 0.7+ (no wrap between): the property follows frac(Time) each frame.
        static void CheckDriven()
        {
            if (effect.EffectTime < (drivenSamples == 0 ? 0.3 : 0.7)) return;
            try
            {
                Require(string.IsNullOrEmpty(effect.LastError), "No error: " + effect.LastError);
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "One GPU runtime.");
                Require(gpu[0].DrivenModelInputCount == 1, "One driven model input (" + gpu[0].DrivenModelInputCount + ").");
                var time = effect.EffectTime;
                var color = gpu[0].ReadModelVectorForDiagnostics(0, "_Color");
                Require(color != new Vector4(1, 1, 1, 1) && color != Vector4.zero, "The driven Color is not a default: " + color);
                Require(Math.Abs(color.y - 0.25f) < 1e-4 && Math.Abs(color.z - 0.5f) < 1e-4 && Math.Abs(color.w - 1) < 1e-4,
                    "The driven Color has G/B/A = 0.25/0.5/1: " + color);
                var fraction = time - Math.Floor(time);
                var error = Math.Abs(color.x - fraction);
                Require(Math.Min(error, 1 - error) < 0.05, "The driven Color's R is frac(time) " + fraction + ": " + color);
                if (drivenSamples++ == 0)
                {
                    firstTime = time;
                    firstColor = color;
                    return;
                }
                EditorApplication.update -= CheckDriven;
                Require(Math.Abs(color.x - firstColor.x) > 0.2, "The driven Color changes between frames: " + firstColor + " -> " + color);
                File.WriteAllText(ResultPath, "t0=" + firstTime + " color0=" + firstColor + " t1=" + time + " color1=" + color +
                    "\nPASS: Unity updates a GPU model's graph-driven material input every frame\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= CheckDriven;
                Finish(error);
            }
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
                LiberaTestCapture.Save(pixels, "pixels");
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
            Time.captureDeltaTime = 0;
            SessionState.EraseBool(DrivenKey);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
