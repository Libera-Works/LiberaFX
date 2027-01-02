using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #123 fluid grid pool (docs/design/fluid-prealloc.md): LiberaFxFluidPool.Prewarm allocates a package's Fluid 2D and
    /// Fluid 3D grids, the next Play allocates nothing (Statistics.allocations unchanged, reuses grow), Stop returns the
    /// grids once the GPU is done, a second Play reuses them again, and a profile fluidMemoryMiB cap drops a fluid that
    /// does not fit while the effect keeps playing.
    /// Env: LIBERAFX_UNITY_FLUID_SAMPLES (folder with Fluid3DSmoke.lfxp), LIBERAFX_FLUID_PACKAGE (a Fluid 2D package).
    /// Run LiberaFx.Unity.Editor.LiberaFluidPoolVerification.Run (no -quit); it exits the Editor.
    /// </summary>
    public static class LiberaFluidPoolVerification
    {
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "fluid-pool-verification.txt");
        static LiberaFxEffectAsset volumeAsset, fluidAsset;
        static LiberaFxEffect volume, fluid;
        static string report = "";
        static int step, waited;
        static double waitStart;
        static LiberaFxFluidPoolStatistics prewarmed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            waitStart = EditorApplication.timeSinceStartup;
            EditorApplication.update += WaitForEarlierFluids;
        }

        // A stopped fluid gives its grids back when the GPU is done with them, some 0.3 s later (LiberaGpuRetirement). In a
        // shared editor the test before may have stopped one just now. One that still has them after 10 s is a leak.
        static void WaitForEarlierFluids()
        {
            var waited = EditorApplication.timeSinceStartup - waitStart;
            var earlier = LiberaFxFluidPool.Statistics;
            if (earlier.live != 0 && waited < 10) return;
            EditorApplication.update -= WaitForEarlierFluids;
            Note($"before, after {waited:F2} s", earlier);
            try
            {
                Require(earlier.live == 0, "A fluid from before this test still holds its grids after 10 s");
                Begin();
            }
            catch (Exception error) { Finish(error); }
        }

        static void Begin()
        {
            try
            {
                var samples = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FLUID_SAMPLES");
                var package = Environment.GetEnvironmentVariable("LIBERAFX_FLUID_PACKAGE");
                Require(!string.IsNullOrEmpty(samples) && File.Exists(Path.Combine(samples, "Fluid3DSmoke.lfxp")),
                    "Set LIBERAFX_UNITY_FLUID_SAMPLES to a folder with Fluid3DSmoke.lfxp.");
                Require(!string.IsNullOrEmpty(package) && File.Exists(package), "Set LIBERAFX_FLUID_PACKAGE to a Fluid 2D package.");
                volumeAsset = Load(Path.Combine(samples, "Fluid3DSmoke.lfxp"));
                fluidAsset = Load(package);
                LiberaFxRuntimeProfile.Clear();
                LiberaFxFluidPool.Trim();
                var before = LiberaFxFluidPool.Statistics;
                Require(LiberaFxFluidPool.Prewarm(volumeAsset) == 1, "Prewarm makes one Fluid 3D grid set: " + LiberaFxFluidPool.Statistics);
                Require(LiberaFxFluidPool.Prewarm(fluidAsset) >= 1, "Prewarm makes the Fluid 2D grid set: " + LiberaFxFluidPool.Statistics);
                Require(LiberaFxFluidPool.Prewarm(volumeAsset) == 1, "A second Prewarm allocates nothing more");
                prewarmed = LiberaFxFluidPool.Statistics;
                Note("prewarmed", prewarmed);
                Require(prewarmed.allocations - before.allocations == prewarmed.idle && prewarmed.idle >= 2 && prewarmed.live == 0,
                    "Prewarm allocates idle grids only");
                volume = Play(volumeAsset, "Fluid pool volume");
                fluid = Play(fluidAsset, "Fluid pool 2D");
                Note("played", LiberaFxFluidPool.Statistics);
                EditorApplication.update += Update;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Update()
        {
            try
            {
                switch (step)
                {
                    case 0: // first play: everything came from the pool
                        Advance();
                        // #622: fluids of a verification before this one in the same editor can still have their place in the line for a picture or two.
                        if (volume.RootVolumesForDiagnostics.Count == 1 && volume.RootVolumesForDiagnostics[0].SimulationTime == 0 && ++waited < 10) return;
                        var playing = LiberaFxFluidPool.Statistics;
                        Note("playing", playing);
                        Require(playing.allocations == prewarmed.allocations, "Play after Prewarm allocates no grid");
                        Require(playing.reuses - prewarmed.reuses == prewarmed.idle && playing.live == prewarmed.idle,
                            "Play reuses every prewarmed grid set");
                        Require(volume.RootVolumesForDiagnostics.Count == 1 && volume.RootVolumesForDiagnostics[0].SimulationTime > 0,
                            "The pooled Fluid 3D simulates");
                        Require(fluid.RootFluidsForDiagnostics.Count >= 1, "The pooled Fluid 2D runs");
                        Stop();
                        waitStart = EditorApplication.timeSinceStartup;
                        step = 1;
                        break;
                    case 1: // stop: the grids return once their retirement ran
                        if (LiberaFxFluidPool.Statistics.live != 0 && EditorApplication.timeSinceStartup - waitStart < 60) return;
                        var stopped = LiberaFxFluidPool.Statistics;
                        Note("stopped", stopped);
                        Require(stopped.live == 0 && stopped.idle == prewarmed.idle, "Stop returns every grid set to the pool");
                        volume = Play(volumeAsset, "Fluid pool volume again");
                        fluid = Play(fluidAsset, "Fluid pool 2D again");
                        Advance();
                        var again = LiberaFxFluidPool.Statistics;
                        Note("replayed", again);
                        Require(again.allocations == prewarmed.allocations && again.live == prewarmed.idle, "A second Play reuses the returned grids");
                        Stop();
                        waitStart = EditorApplication.timeSinceStartup;
                        step = 2;
                        break;
                    case 2: // cap: fluidMemoryMiB = 1 keeps the 2D grid but drops the 3D volume
                        if (LiberaFxFluidPool.Statistics.live != 0 && EditorApplication.timeSinceStartup - waitStart < 60) return;
                        Require(LiberaFxRuntimeProfile.SetText("[limits]\nfluidMemoryMiB = 1\n", out var error), "Profile: " + error);
                        Require(LiberaFxFluidPool.Prewarm(volumeAsset) == 0, "The cap evicts idle grids and stops Prewarm");
                        var capped = LiberaFxFluidPool.Statistics;
                        volume = Play(volumeAsset, "Fluid pool capped volume");
                        Advance();
                        var dropped = LiberaFxFluidPool.Statistics;
                        Note("capped", dropped);
                        Require(dropped.drops == capped.drops + 1 && volume.RootVolumesForDiagnostics.Count == 0,
                            "Over the cap the volume is dropped and counted; the effect still plays");
                        Require(System.Linq.Enumerable.Single(volume.Statistics.Counters, counter => counter.Id == "fluidDrops").Value == 1, "The effect's statistics count the fluid");
                        volume.Stop();
                        LiberaFxRuntimeProfile.Clear();
                        EditorApplication.update -= Update;
                        LiberaFxFluidPool.Trim();
                        File.WriteAllText(ResultPath, report + "PASS: Unity fluid grid pool\n");
                        Finish(null);
                        break;
                }
            }
            catch (Exception error) { EditorApplication.update -= Update; Finish(error); }
        }

        static LiberaFxEffectAsset Load(string path)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(path));
            return asset;
        }

        static LiberaFxEffect Play(LiberaFxEffectAsset asset, string name)
        {
            var owner = new GameObject(name);
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxEffect>();
            Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, name + " setup: " + component.LastError);
            owner.SetActive(true);
            Require(component.Play() == NativeResult.Ok, name + " play: " + component.LastError);
            return component;
        }

        static void Advance()
        {
            for (var frame = 0; frame < 4; ++frame)
            {
                Require(volume.AdvancePreview(1.0 / 30) == NativeResult.Ok, "Volume advance: " + volume.LastError);
                if (fluid) Require(fluid.AdvancePreview(1.0 / 30) == NativeResult.Ok, "Fluid advance: " + fluid.LastError);
            }
        }

        static void Stop()
        {
            volume.Stop();
            fluid.Stop();
            UnityEngine.Object.DestroyImmediate(volume.gameObject);
            UnityEngine.Object.DestroyImmediate(fluid.gameObject);
            fluid = null;
        }

        static void Note(string label, LiberaFxFluidPoolStatistics statistics)
        {
            report += label + ": " + statistics + "\n";
            File.WriteAllText(ResultPath, "STARTED\n" + report);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message + "\n" + report + "now: " + LiberaFxFluidPool.Statistics);
        }

        static void Finish(Exception error)
        {
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
