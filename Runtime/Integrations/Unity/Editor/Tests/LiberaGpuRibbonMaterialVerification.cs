using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #181: a GPU Ribbon Renderer takes its look through the Material pin on the GPU Particle. With an Engine Material
    /// (Unlit/Color red, bound to /Game/LiberaTests/M_RibbonSurface) the strips the GPU builds are expanded
    /// into a surface drawn with it; with a Procedural Material the strip pass samples its texture. A camera render of
    /// each must show it (red for the Engine Material). Same contract as Unreal's Libera.Editor.GpuRibbonMaterial and
    /// Godot's gpu_ribbon_material_smoke.gd.
    /// Fixtures: dotnet run --project Tests -- --topology-fixtures DIR (gpu-ribbon-engine / gpu-ribbon-procedural and
    /// gpu-ribbon-material.txt); set LIBERAFX_UNITY_TOPOLOGY_FIXTURES=DIR.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuRibbonMaterialVerification
    {
        const string Key = "LiberaGpuRibbonMaterialVerification.Active";
        static string[][] lines;
        static string directory, report;
        static Material red;
        static LiberaFxSpawnableComponent effect;
        static int current, startFrame;
        static Camera camera;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-ribbon-material-verification.txt");

        static LiberaGpuRibbonMaterialVerification() => EditorApplication.playModeStateChanged += Changed;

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
                directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_TOPOLOGY_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_TOPOLOGY_FIXTURES.");
                lines = File.ReadAllLines(Path.Combine(directory, "gpu-ribbon-material.txt")).Select(line => line.Split(' ')).ToArray();
                Require(lines.Length == 2, "Two GPU ribbon material fixtures (engine, procedural).");
                camera = new GameObject("GPU ribbon camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -4); // close: the strips are thin, and Unlit/Color culls back faces
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                var light = new GameObject("GPU ribbon light").AddComponent<Light>();
                light.type = LightType.Directional;
                light.transform.rotation = Quaternion.Euler(30, 20, 0);
                // Unlit and untouched by the strips' vertex colour (Libera/Metaball multiplies by it): the picture is red where the surface is.
                var shader = Shader.Find("Unlit/Color");
                Require(shader != null && shader.isSupported, "The Unlit/Color shader is unavailable.");
                red = new Material(shader) { color = Color.red };
                report = "";
                current = 0;
                Spawn();
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        // One effect at a time in the picture: the fixture `current` names.
        static void Spawn()
        {
            var name = lines[current][0];
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = lines[current][1], spawnRate = 1, sizeScale = 1 } });
            Set(bindings, "renderAssets", Array.Empty<LiberaFxUnityRenderAssetBinding>());
            Set(bindings, "materials", new[] { new LiberaFxUnityMaterialBinding { assetIdentity = "/Game/LiberaTests/M_RibbonSurface",
                material = red, tintPropertyName = "_Color" } });
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, name + ".lfxp")));
            var owner = new GameObject(name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + name + ": " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play " + name + ": " + effect.LastError);
            startFrame = Time.frameCount;
        }

        static void Check()
        {
            if (Time.frameCount < startFrame + 30 || effect.ElapsedTime < 0.5) return;
            try
            {
                var name = lines[current][0];
                Require(string.IsNullOrEmpty(effect.LastError), name + " has no error: " + effect.LastError);
                var engine = name.EndsWith("engine", StringComparison.Ordinal);
                var topologies = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>()
                    .SelectMany(gpu => Enumerable.Range(0, gpu.TopologyCount).Select(gpu.Topology)).ToArray();
                // The Engine Material draws the strips as a surface; the Procedural Material keeps the strip pass.
                Require(topologies.Length == 1 && (topologies[0].Surface != null) == engine,
                    name + (engine ? " draws its ribbon as an Engine Material surface" : " draws strips") + $" ({topologies.Length} GPU topologies).");
                var (lit, redPixels) = Coverage();
                report += $"{name}: lit={lit} red={redPixels}\n";
                if (engine) Require(redPixels > 50, name + ": the Engine Material draws the ribbon surface: " + report);
                else Require(lit > 50, name + ": the Procedural Material's strips are visible: " + report);
                UnityEngine.Object.Destroy(effect.gameObject);
                if (++current < lines.Length)
                {
                    Spawn();
                    return;
                }
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, report + "PASS: Unity draws GPU ribbons with their Material pin\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static (int Lit, int Red) Coverage()
        {
            var target = new RenderTexture(512, 512, 24);
            var pixels = new Texture2D(512, 512, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, 512, 512), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, "pixels");
                int lit = 0, red = 0;
                foreach (var pixel in pixels.GetPixels32())
                {
                    if (pixel.r + pixel.g + pixel.b > 30) ++lit;
                    if (pixel.r > 60 && pixel.g < 30 && pixel.b < 30) ++red;
                }
                return (lit, red);
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                UnityEngine.Object.Destroy(target);
                UnityEngine.Object.Destroy(pixels);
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
