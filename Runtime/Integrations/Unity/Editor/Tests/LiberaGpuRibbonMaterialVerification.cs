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
    /// (Libera/Metaball tinted red, bound to /Game/LiberaTests/M_RibbonSurface) the strips the GPU builds are expanded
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
        static LiberaFxSpawnableComponent[] effects;
        static string[] names;
        static Camera camera;
        static int startFrame;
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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_TOPOLOGY_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_TOPOLOGY_FIXTURES.");
                var lines = File.ReadAllLines(Path.Combine(directory, "gpu-ribbon-material.txt")).Select(line => line.Split(' ')).ToArray();
                Require(lines.Length == 2, "Two GPU ribbon material fixtures (engine, procedural).");
                camera = new GameObject("GPU ribbon camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                var light = new GameObject("GPU ribbon light").AddComponent<Light>();
                light.type = LightType.Directional;
                light.transform.rotation = Quaternion.Euler(30, 20, 0);
                var shader = Shader.Find("Libera/Metaball");
                Require(shader != null && shader.isSupported, "The Libera/Metaball shader is unavailable.");
                var red = new Material(shader) { color = Color.red };
                names = lines.Select(parts => parts[0]).ToArray();
                effects = new LiberaFxSpawnableComponent[lines.Length];
                for (var i = 0; i < lines.Length; ++i)
                {
                    var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                    Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = lines[i][1], spawnRate = 1, sizeScale = 1 } });
                    Set(bindings, "renderAssets", Array.Empty<LiberaFxUnityRenderAssetBinding>());
                    Set(bindings, "materials", new[] { new LiberaFxUnityMaterialBinding { assetIdentity = "/Game/LiberaTests/M_RibbonSurface",
                        material = red, tintPropertyName = "_Color" } });
                    var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                    asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, names[i] + ".lfxp")));
                    var owner = new GameObject(names[i]);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxSpawnableComponent>();
                    Require(effects[i].ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + names[i] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + names[i] + ": " + effects[i].LastError);
                }
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            if (Time.frameCount < startFrame + 30 || Array.Exists(effects, effect => effect.ElapsedTime < 0.5)) return;
            EditorApplication.update -= Check;
            try
            {
                var report = "";
                for (var i = 0; i < effects.Length; ++i)
                {
                    Require(string.IsNullOrEmpty(effects[i].LastError), names[i] + " has no error: " + effects[i].LastError);
                    // One effect at a time in the picture.
                    for (var other = 0; other < effects.Length; ++other) effects[other].gameObject.SetActive(other == i);
                    var (lit, red) = Coverage();
                    report += $"{names[i]}: lit={lit} red={red}\n";
                    if (names[i].EndsWith("engine", StringComparison.Ordinal))
                        Require(red > 50, names[i] + ": the Engine Material draws the ribbon surface: " + report);
                    else
                        Require(lit > 50, names[i] + ": the Procedural Material's strips are visible: " + report);
                }
                File.WriteAllText(ResultPath, report + "PASS: Unity draws GPU ribbons with their Material pin\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static (int Lit, int Red) Coverage()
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
