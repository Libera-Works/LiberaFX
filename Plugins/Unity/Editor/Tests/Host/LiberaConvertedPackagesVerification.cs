using System;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #74: what `LiberaFxConverter batch` writes from a project, without the editor, is imported as a user imports it (a .lfxp file in
    /// Assets) and plays: it is seen, Stop takes it away, and Play shows it again. GpuFireworks: GPU particles whose children start where
    /// they end. No binding asset is made for them (#509), as in a first try. GpuFluidVelocity: GPU particles in a Fluid 2D. GpuRibbonDust: GPU and CPU particles in one effect.
    /// Then another package takes the place of the file while the component stays as it is, and last a binding asset that somebody made for an older
    /// version of the effect (saved with the spawn rate and the size that a binding had until 2027-01-01, and a texture that nothing reads any more) does no harm.
    /// As Unreal's Libera.Runtime.ConvertedPackages. Fixtures: Tests/Fixtures/converted-effects.txt, written by regen-fixtures.py; set
    /// LIBERAFX_UNITY_CONVERTED_FIXTURES. Exits the Editor (0 = pass).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaConvertedPackagesVerification
    {
        const string Key = "LiberaConvertedPackagesVerification.Active";
        const string AssetPath = "Assets/LiberaConvertedPackagesVerification.lfxp";
        const string BindingsPath = "Assets/LiberaConvertedPackagesVerification.asset";
        const int Size = 640;

        // Steps to play, then metres: what the camera looks at above the effect, and how far away it stands.
        static readonly (string Name, int Steps, float Height, float Distance, Start How)[] Cases =
        {
            ("GpuFireworks", 180, 8, 30, Start.Placed), ("GpuFluidVelocity", 120, 0, 2, Start.Placed), ("GpuRibbonDust", 120, 1, 25, Start.Placed),
            ("GpuFireworks", 180, 8, 30, Start.Reimported), ("GpuFireworks", 180, 8, 30, Start.OldBindings)
        };
        enum Start { Placed, Reimported, OldBindings }

        static string directory, report;
        static int at, phase, startFrame; // phase 0: the first play, 1: stopped, 2: the second play, 3: stopped
        static LiberaFxEffect effect;
        static Camera camera;

        static LiberaConvertedPackagesVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureFramerate = 60;
                directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_CONVERTED_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_CONVERTED_FIXTURES.");
                camera = new GameObject("Converted packages camera").AddComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                camera.aspect = 1;
                camera.fieldOfView = 60;
                report = "";
                at = 0;
                Load();
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Load()
        {
            var one = Cases[at];
            camera.transform.position = new Vector3(0, one.Height, -one.Distance);
            var file = Path.Combine(directory, one.Name + ".unity.lfxp");
            File.Copy(file, AssetPath, true);
            AssetDatabase.ImportAsset(AssetPath, ImportAssetOptions.ForceSynchronousImport);
            var asset = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(AssetPath);
            Require(asset, one.Name + " did not import.");
            if (one.How != Start.Reimported)
            {
                if (effect) Object.DestroyImmediate(effect.gameObject);
                var owner = new GameObject("Converted package");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, one.How == Start.OldBindings ? OldBindings(File.ReadAllBytes(file)) : null) == NativeResult.Ok,
                    "Configure " + one.Name + ": " + effect.LastError);
                effect.SkipUnseenDraws = false;
                owner.SetActive(true);
            }
            phase = 0;
            Play();
        }

        static LiberaFxUnityBindingAsset OldBindings(byte[] package)
        {
            var bindings = LiberaPerViewVerification.GpuBindings(package);
            Require(bindings && bindings.GpuPrograms.Length > 0, "The package has GPU particles to bind.");
            var ids = bindings.GpuPrograms.Select(entry => entry.nodeId).ToArray();
            AssetDatabase.CreateAsset(bindings, BindingsPath);
            AssetDatabase.SaveAssets();
            var saved = Regex.Replace(File.ReadAllText(BindingsPath), @"^( *)- nodeId:.*$", "$0\n$1  spawnRate: 7\n$1  sizeScale: 3", RegexOptions.Multiline);
            Require(Regex.Matches(saved, "sizeScale: 3").Count == ids.Length, "The old asset is written as text:\n" + saved);
            Resources.UnloadAsset(bindings);
            File.WriteAllText(BindingsPath, saved);
            AssetDatabase.ImportAsset(BindingsPath, ImportAssetOptions.ForceSynchronousImport | ImportAssetOptions.ForceUpdate);
            bindings = AssetDatabase.LoadAssetAtPath<LiberaFxUnityBindingAsset>(BindingsPath);
            Require(bindings && bindings.GpuPrograms.Select(entry => entry.nodeId).SequenceEqual(ids), "An asset saved with a spawn rate and a size loads.");
            foreach (var entry in bindings.GpuPrograms)
                entry.textures = new[] { new LiberaGpuTextureBinding { resourceId = "GoneFlowMap", texture = Texture2D.grayTexture } };
            return bindings;
        }

        static void Play()
        {
            Require(effect.Play() == NativeResult.Ok, "Play " + Cases[at].Name + " (" + Cases[at].How + "): " + effect.LastError);
            startFrame = Time.frameCount;
        }

        static void Check()
        {
            try
            {
                var stopped = phase % 2 == 1;
                if (Time.frameCount < startFrame + (stopped ? 2 : Cases[at].Steps)) return;
                var label = $"{Cases[at].Name}-{Cases[at].How}-{(stopped ? "stopped" : "play")}-{phase / 2}";
                Require(string.IsNullOrEmpty(effect.LastError), label + " has no error: " + effect.LastError);
                var lit = Lit(label);
                report += $"{label}: {lit} pixels lit\n";
                Require(stopped ? lit == 0 : lit > 300, stopped ? "The effect is gone after Stop.\n" + report : "The effect is seen.\n" + report);
                if (!stopped)
                {
                    Require(effect.Stop() == NativeResult.Ok, "Stop " + label + ": " + effect.LastError);
                    startFrame = Time.frameCount;
                }
                if (++phase < 4)
                {
                    if (phase == 2) Play();
                    return;
                }
                if (++at < Cases.Length) Load();
                else Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static int Lit(string label)
        {
            var target = new RenderTexture(Size, Size, 24);
            var pixels = new Texture2D(Size, Size, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, label);
                return pixels.GetPixels32().Count(pixel => Math.Max(pixel.r, Math.Max(pixel.g, pixel.b)) > 20);
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(pixels);
            }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Check;
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            AssetDatabase.DeleteAsset(AssetPath);
            AssetDatabase.DeleteAsset(BindingsPath);
            if (error != null) Debug.LogError("Converted packages FAILED: " + error);
            else Debug.Log("PASS: Unity imports and plays what the command line converter writes\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
