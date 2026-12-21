using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// World forces on a Fluid 2D (world-layers.md §4.6), same expectations as Unreal's Libera.Runtime.Spawnable.FluidWind:
    /// FluidWind (smoke whose World force reads Air, where Breeze blows +X) leans right; FluidSmoke rises straight.
    /// Fixtures: ParticleSamplesTests with LIBERAFX_AUTHORING_SAMPLE_FIXTURES=DIR; set LIBERAFX_UNITY_FLUID_SAMPLES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaFluidWindVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFluidWindVerification
    {
        const string Key = "LiberaFluidWindVerification.Active";
        static readonly string[] Names = { "FluidSmoke", "FluidWind" };
        static LiberaFxSpawnableComponent[] effects;
        static int startFrame;
        static LiberaFxFieldReceiver receiver;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "fluid-wind-verification.txt");

        static LiberaFluidWindVerification() => EditorApplication.playModeStateChanged += Changed;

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
                // Fixed 1/60 s frames like Unreal and Godot (batchmode otherwise runs thousands of tiny frames).
                Time.captureDeltaTime = 1f / 60f;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FLUID_SAMPLES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_FLUID_SAMPLES.");
                var camera = new GameObject("Fluid wind camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -10);
                camera.tag = "MainCamera";
                effects = new LiberaFxSpawnableComponent[Names.Length];
                for (var i = 0; i < Names.Length; ++i)
                {
                    var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                    asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, Names[i] + ".lfxp")));
                    // Far apart: Breeze (radius 4) must not reach the other smoke.
                    var owner = new GameObject(Names[i]);
                    owner.transform.position = new Vector3((1 - i) * 20, 0, 0);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxSpawnableComponent>();
                    Require(effects[i].ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                        "Configure " + Names[i] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + Names[i] + ": " + effects[i].LastError);
                    // The owner's transform reaches the effect only through its Owner Matrix (#92): the fixture
                    // wires it, and the host value is set from the owner (Ok when the package has no Owner Matrix).
                    Require(effects[i].SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix " + Names[i] + ": " + effects[i].LastError);
                }
                var receiverObject = new GameObject("Receiver");
                receiverObject.transform.position = new Vector3(0, 0, 0);
                receiver = receiverObject.AddComponent<LiberaFxFieldReceiver>();
                receiver.tags.Add("Libera.Wind");
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (Time.time < 2) return;
                EditorApplication.update -= Check;
                var wind = receiver.QueryAt(receiver.transform.position);
                report += $"Wind at FluidWind's center: force {wind.force:F4} influence {wind.influence:F4} count {wind.count}\n";
                var still = Measure(0);
                var windy = Measure(1);
                Require(still.density > 1e-3 && windy.density > 1e-3, "Both smokes have density: " + report);
                Require(Math.Abs(still.centroid) < .02 && Math.Abs(still.velocity) < .02, "Still smoke rises straight up: " + report);
                Require(windy.velocity > still.velocity + .05, "The Breeze World force pushes the air along +X: " + report);
                Require(windy.centroid > still.centroid + .03, "The wind carries the smoke to the right: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity Fluid 2D World forces match Unreal\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static (double density, double centroid, double velocity) Measure(int index)
        {
            var fluids = effects[index].RootFluidsForDiagnostics;
            Require(fluids.Count == 1, Names[index] + " runs one Fluid 2D, got " + fluids.Count + " " + effects[index].LastError);
            fluids[0].GetGridSize(out var width, out var height);
            var velocity = new Vector4[width * height];
            var dye = new Vector4[width * height];
            fluids[0].FieldForDiagnostics(0).GetData(velocity);
            fluids[0].FieldForDiagnostics(2).GetData(dye);
            double density = 0, weighted = 0, vx = 0;
            for (var cell = 0; cell < width * height; ++cell)
            {
                var d = Math.Max(dye[cell].w, 0);
                density += d;
                weighted += d * (((cell % width) + .5) / width - .5);
                vx += velocity[cell].x;
            }
            var result = (density, density > 0 ? weighted / density : 0, vx / (width * height));
            report += $"{Names[index]} {width}x{height}: density {result.density:F3}, centroid x {result.Item2:F4}, mean velocity x {result.Item3:F4}\n";
            return result;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
