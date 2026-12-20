using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Fluid Field (docs/design/field-kinds.md §7.1) in Unity, as Unreal's Libera.Runtime.FluidField: one effect with
    /// a Fluid 2D tagged Libera.Ink and a Fluid 3D tagged Libera.Smoke, both read by its own Flow (Collect Libera
    /// Fluids). Each fluid reduces its coarse grid on the GPU and an AsyncGPUReadback brings it back a few frames late;
    /// the check waits for both grids, however many frames a busy machine plays meanwhile.
    /// Fixtures: CommentImageSmokeTests --world-field-fixtures DIR (fluid-field.txt); set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaFluidFieldVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFluidFieldVerification
    {
        const string Key = "LiberaFluidFieldVerification.Active";
        const double LimitSeconds = 60; // only stops a run whose readback never lands
        static LiberaFxSpawnableComponent effect;
        static double startRealtime;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "fluid-field-verification.txt");

        static LiberaFluidFieldVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Time.captureDeltaTime = 1f / 30f;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_WORLD_FIELD_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES.");
                var parts = File.ReadAllText(Path.Combine(directory, "fluid-field.txt")).Trim().Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                Require(parts.Length == 3, "fluid-field.txt names the fixture.");
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, parts[1])));
                var owner = new GameObject("Fluid Field");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                    "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                Require(effect.SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix: " + effect.LastError);
                startRealtime = EditorApplication.timeSinceStartup;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (Time.time < 1.4f) return;
                var sources = new List<(string Kind, LiberaFluidFieldReadback Field)>();
                foreach (var fluid in effect.RootFluidsForDiagnostics)
                    if (fluid.FluidField != null) sources.Add(("Fluid 2D", fluid.FluidField));
                foreach (var volume in effect.RootVolumesForDiagnostics)
                    if (volume.FluidField != null) sources.Add(("Fluid 3D", volume.FluidField));
                Require(sources.Count == 2, "Both tagged fluids are Fluid Field sources: " + sources.Count + " " + effect.LastError);
                var waited = EditorApplication.timeSinceStartup - startRealtime;
                if (waited < LimitSeconds && sources.Any(source => source.Field.Deliveries == 0)) return;
                EditorApplication.update -= Check;
                var report = $"waited {waited:F1} s, {Time.time:F1} s of game time\n";
                foreach (var (kind, field) in sources) report += Verify(kind, field, report);
                File.WriteAllText(ResultPath, report + "PASS: Unity Fluid 2D and Fluid 3D grids reach Collect Libera Fluids\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static string Verify(string kind, LiberaFluidFieldReadback field, string before)
        {
            var line = $"{kind} ({field.Grid.tags[0]}): {field.Deliveries} grids read back, newest max speed {field.LastMaxSpeed:F3} m/s\n";
            Require(field.Deliveries > 0, kind + " grid arrives for Collect Libera Fluids: " + before + line);
            Require(field.LastMaxSpeed > 1e-3f, kind + " grid carries its flow: " + before + line);
            return line;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            if (effect) effect.Stop();
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
