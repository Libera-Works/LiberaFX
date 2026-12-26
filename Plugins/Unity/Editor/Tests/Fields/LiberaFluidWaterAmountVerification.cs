using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #484, #498: water in a closed tank that rocks, side view and 3D: its amount stays, and it does not turn into haze. Unreal
    /// (Libera.Runtime.Spawnable.FluidWaterAmount) and Godot (fluid_water_amount_smoke) check the same packages and numbers.
    /// Fixtures: LiberaFx.Tests --particle-sample-fixtures DIR; set LIBERAFX_UNITY_FLUID_SAMPLES=DIR.
    /// LIBERAFX_WATER_SECONDS: another time than 6 s, to measure how far rounding drifts.
    /// Run LiberaFx.Unity.Editor.LiberaFluidWaterAmountVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFluidWaterAmountVerification
    {
        const string Key = "LiberaFluidWaterAmountVerification.Active";
        static readonly string[] Names = { "RockingWater", "RockingTank" };
        static LiberaFxEffect[] effects;
        static readonly double[] amount = new double[2], speed = new double[2];
        static int seconds, second;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "fluid-water-amount-verification.txt");

        static LiberaFluidWaterAmountVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var camera = new GameObject("Fluid water camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -10);
                camera.tag = "MainCamera";
                effects = new LiberaFxEffect[Names.Length];
                for (var i = 0; i < Names.Length; ++i)
                {
                    var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, Names[i] + ".lfxp")));
                    var owner = new GameObject(Names[i]);
                    owner.transform.position = new Vector3(i * 4, 0, 0);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxEffect>();
                    Require(effects[i].ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                        "Configure " + Names[i] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + Names[i] + ": " + effects[i].LastError);
                }
                seconds = int.TryParse(Environment.GetEnvironmentVariable("LIBERAFX_WATER_SECONDS"), out var wanted) ? wanted : 6;
                second = 0;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (Time.time < second) return;
                for (var i = 0; i < Names.Length; ++i)
                {
                    var (now, edge, fullest, fastest) = Measure(i);
                    if (second == 0) amount[i] = now;
                    speed[i] = Math.Max(speed[i], fastest);
                    report += $"{Names[i]} {Time.time:F2} s: {now:F6} of {amount[i]:F6} cells of water ({now / amount[i] - 1:E3}), edge {edge:F2} cells per column, " +
                        $"fullest {fullest:F4}, {fastest:F2} m/s\n";
                    Require(amount[i] > 100 && Math.Abs(now - amount[i]) < .0001 * amount[i], Names[i] + " keeps its water: " + report);
                    Require(edge < 4 && fullest > .95, Names[i] + " keeps a clear surface: " + report);
                }
                if (++second <= seconds) return;
                EditorApplication.update -= Check;
                Require(speed[0] > .3 && speed[1] > .3, "The water rocks: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity keeps the amount of water\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static (double amount, double edge, double fullest, double speed) Measure(int index)
        {
            int cells, columns;
            Vector4[] motion, state;
            var flat = index == 0;
            if (flat)
            {
                var fluids = effects[index].RootFluidsForDiagnostics;
                Require(fluids.Count == 1, Names[index] + " runs one Fluid 2D, got " + fluids.Count + " " + effects[index].LastError);
                fluids[0].GetGridSize(out var width, out var height);
                columns = width;
                cells = width * height;
                motion = new Vector4[cells];
                state = new Vector4[cells];
                fluids[0].FieldForDiagnostics(0).GetData(motion);
                fluids[0].FieldForDiagnostics(2).GetData(state);
            }
            else
            {
                var volumes = effects[index].RootVolumesForDiagnostics;
                Require(volumes.Count == 1, Names[index] + " runs one Fluid 3D, got " + volumes.Count + " " + effects[index].LastError);
                columns = (int)(volumes[0].Settings.width * volumes[0].Settings.depth);
                cells = (int)volumes[0].Settings.CellCount;
                motion = state = new Vector4[cells * 2];
                volumes[0].Published.GetData(motion);
            }
            double sum = 0, edge = 0, fullest = 0, fastest = 0;
            for (var cell = 0; cell < cells; ++cell)
            {
                var fraction = flat ? state[cell].w : state[cells + cell].z;
                sum += fraction;
                fullest = Math.Max(fullest, fraction);
                if (fraction > .05f && fraction < .95f) edge += 1.0 / columns;
                fastest = Math.Max(fastest, new Vector2(motion[cell].x, motion[cell].y).magnitude);
            }
            return (sum, edge, fullest, fastest);
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
