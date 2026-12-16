using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Profiling;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #257 (docs/site/emit-without-new-effects.md): launchers that wait for signals cost close to nothing. 0, 100 and
    /// 1000 components of ElementHits.lfxp (batch fixtures, CommentImageSmokeTests --particle-benchmark-fixtures DIR; set
    /// LIBERAFX_UNITY_EMIT_FIXTURES=DIR) wait with nothing alive; the main thread's player loop time is logged in ms per
    /// frame (steady state). Checks: every launcher still plays after the measured frames, and all take a hit; #272 logs
    /// the frame in which the 1000 launchers take their first hit (each builds a Spawnable instance with procedural textures).
    /// Run LiberaFx.Unity.Editor.LiberaEmitIdleVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaEmitIdleVerification
    {
        const string Key = "LiberaEmitIdleVerification.Active";
        const int Warmup = 30, Frames = 120;
        static readonly int[] Counts = { 0, 100, 1000 };
        static readonly List<LiberaFxSpawnableComponent> effects = new List<LiberaFxSpawnableComponent>();
        static readonly List<string> lines = new List<string>();
        static LiberaFxSpawnableAsset asset;
        static Recorder loop;
        static int stage, frame, hitFrames = -1;
        static double hitWorst;
        static double total, baseline;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "emit-idle-verification.txt");

        static LiberaEmitIdleVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Time.captureFramerate = 60;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_EMIT_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_EMIT_FIXTURES.");
                asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "ElementHits.lfxp")));
                loop = Recorder.Get("PlayerLoop");
                loop.enabled = true;
                stage = 0;
                frame = 0;
                total = 0;
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Step()
        {
            try
            {
                if (hitFrames >= 0)
                {
                    // #272: every launcher took its first hit (each makes a Spawnable instance with procedural textures);
                    // the slowest of the next frames is the frame that built them.
                    hitWorst = Math.Max(hitWorst, loop.elapsedNanoseconds / 1e6);
                    if (++hitFrames < 4) return;
                    lines.Add($"{effects.Count} launchers take their first hit in one frame: {hitWorst:F1} ms for that frame");
                    hitFrames = -1;
                    EditorApplication.update -= Step;
                    foreach (var line in lines) Debug.Log("LIBERA FX emit idle: " + line);
                    File.WriteAllText(ResultPath, "PASS\n" + string.Join("\n", lines) + "\n");
                    Debug.Log("LIBERA FX emit idle verification: PASS");
                    Finish(null);
                    return;
                }
                if (frame++ < Warmup) return;
                total += loop.elapsedNanoseconds / 1e6;
                if (frame < Warmup + Frames) return;
                var ms = total / Frames;
                var count = Counts[stage];
                if (count == 0) baseline = ms;
                else
                    lines.Add($"{count} waiting launchers, nothing alive: {ms:F3} ms per frame ({baseline:F3} without launchers, " +
                              $"{(ms - baseline) * 1000 / count:F2} us per launcher)");
                if (++stage < Counts.Length)
                {
                    while (effects.Count < Counts[stage]) effects.Add(Launch(effects.Count));
                    frame = 0;
                    total = 0;
                    return;
                }
                EditorApplication.update -= Step;
                var playing = 0;
                foreach (var effect in effects) if (!effect.IsRootFinished && !effect.IsForceTerminated) ++playing;
                Require(playing == effects.Count, $"Every launcher still waits ({playing} of {effects.Count} playing).");
                foreach (var effect in effects)
                    Require(effect.FireGameSignalAt("HitFire", effect.transform.position + Vector3.up) == NativeResult.Ok,
                        "A waiting launcher takes a hit: " + effect.LastError);
                EditorApplication.update += Step;
                hitFrames = 0;
                hitWorst = 0;
            }
            catch (Exception error) { EditorApplication.update -= Step; Finish(error); }
        }

        static LiberaFxSpawnableComponent Launch(int index)
        {
            var owner = new GameObject("Launcher " + index);
            owner.transform.position = new Vector3(index % 40, 0, index / 40);
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                "Configure: " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            return effect;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            hitFrames = -1;
            SessionState.EraseBool(Key);
            if (loop != null) loop.enabled = false;
            foreach (var effect in effects) if (effect) UnityEngine.Object.DestroyImmediate(effect.gameObject);
            effects.Clear();
            lines.Clear();
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
