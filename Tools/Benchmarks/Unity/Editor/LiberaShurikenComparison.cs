// Engine comparison (#144): batch-mode entry points. Each enters Play Mode in a fresh scene, runs one driver and
// exits the Editor (0 = success).
//   -executeMethod LiberaFx.Benchmarks.Editor.LiberaShurikenComparison.Timing
//   -executeMethod LiberaFx.Benchmarks.Editor.LiberaShurikenComparison.Capture   (needs a graphics device)
// Environment: LIBERAFX_COMPARISON_FIXTURES (Tests --engine-comparison-fixtures output),
//              LIBERAFX_COMPARISON_OUTPUT (results folder).
// Rerun with Tools/Benchmarks/Run-UnityFountainComparison.ps1.
using System;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace LiberaFx.Benchmarks.Editor
{
    [InitializeOnLoad]
    public static class LiberaShurikenComparison
    {
        const string ModeKey = "LiberaShurikenComparison.Mode";

        static LiberaShurikenComparison() => EditorApplication.playModeStateChanged += OnPlayModeChanged;

        public static void Timing() => Begin("timing");
        public static void Capture() => Begin("capture");

        static void Begin(string mode)
        {
            try
            {
                Require(!string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_COMPARISON_FIXTURES")), "Set LIBERAFX_COMPARISON_FIXTURES.");
                Require(!string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_COMPARISON_OUTPUT")), "Set LIBERAFX_COMPARISON_OUTPUT.");
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                SessionState.SetString(ModeKey, mode);
                EditorSettings.enterPlayModeOptionsEnabled = true;
                EditorSettings.enterPlayModeOptions = EnterPlayModeOptions.DisableDomainReload | EnterPlayModeOptions.DisableSceneReload;
                EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
            }
            catch (Exception error) { Exit(error.ToString()); }
        }

        static void OnPlayModeChanged(PlayModeStateChange change)
        {
            var mode = SessionState.GetString(ModeKey, "");
            if (change != PlayModeStateChange.EnteredPlayMode || mode.Length == 0) return;
            SessionState.EraseString(ModeKey);
            var fixtures = Environment.GetEnvironmentVariable("LIBERAFX_COMPARISON_FIXTURES");
            var output = Environment.GetEnvironmentVariable("LIBERAFX_COMPARISON_OUTPUT");
            Debug.Log("LIBERA FX comparison: entered Play Mode, mode " + mode);
            var host = new GameObject("LIBERA FX comparison driver");
            if (mode == "timing")
            {
                LiberaShurikenComparisonDriver.Fixtures = fixtures;
                LiberaShurikenComparisonDriver.Output = output;
                LiberaShurikenComparisonDriver.Finished = Exit;
                host.AddComponent<LiberaShurikenComparisonDriver>();
            }
            else
            {
                LiberaShurikenCaptureDriver.Fixtures = fixtures;
                LiberaShurikenCaptureDriver.Output = output;
                LiberaShurikenCaptureDriver.Finished = Exit;
                host.AddComponent<LiberaShurikenCaptureDriver>();
            }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Exit(string error)
        {
            if (error != null) Debug.LogError("LIBERA FX comparison failed: " + error);
            else Debug.Log("LIBERA FX comparison finished.");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
