using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #151 fix 2b (docs/design/cpu-particle-speed.md): a CPU Sprite Renderer with a GPU program draws through the GPU
    /// sprite chain. For each fixture the same live particles are drawn once on the GPU path and once on the CPU path
    /// and every quad instance (axes, position, normal direction, colour) and channels 4-19 must match within float
    /// tolerance. Fixtures (LIBERAFX_CPU_SPRITE_GPU_FIXTURES = the regen-fixtures.py root): the comparison fountain
    /// (Procedural Material), a CPU sprite composition (atlas flipbook, parts), a Direct Draw sprite and the
    /// CameraDustAhead sample (Normalized Age, a named attribute). Then the fountain's per-frame time on both paths
    /// (TIMING lines). Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaCpuSpriteGpuParityVerification
    {
        static readonly List<string> failures = new List<string>();
        const string AtlasIdentity = "/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas";

        public static void Run()
        {
            Exception failure = null;
            var previous = LiberaFxCpuSpriteGpu.Enabled;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            finally { LiberaFxCpuSpriteGpu.Enabled = previous; }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("CPU sprite GPU parity FAILED: " + failure);
            else Debug.Log("PASS: CPU sprites on the GPU sprite chain match the CPU path");
            EditorApplication.Exit(failure == null ? 0 : 1);
        }

        static void Verify()
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_CPU_SPRITE_GPU_FIXTURES");
            Require(Path.IsPathRooted(root ?? "") && Directory.Exists(root), "Supply LIBERAFX_CPU_SPRITE_GPU_FIXTURES.");
            Require(SystemInfo.supportsComputeShaders, "A compute-capable graphics device is required.");
            var cameraObject = new GameObject("CPU sprite GPU parity camera");
            try
            {
                var camera = cameraObject.AddComponent<Camera>();
                cameraObject.tag = "MainCamera";
                cameraObject.transform.position = new Vector3(3, 2, 8);
                cameraObject.transform.LookAt(new Vector3(0, 1, 0));
                // Frames to fill each effect (1/60 s each): the composition's particles live well under a second.
                foreach (var (file, frames) in new[] { ("comparison/engine-fountain-sim-1k.lfxp", 91),
                             ("comparison/engine-fountain-time-1k.lfxp", 31), ("particle-sprite/cpu-composition.lfxp", 18), ("direct-sprite.lfxp", 91), ("samples/CameraDustAhead.lfxp", 91) })
                    Exercise(Path.Combine(root, file), frames, file.Contains("sim-1k"));
            }
            finally
            {
                Object.DestroyImmediate(cameraObject);
            }
        }

        static void Exercise(string path, int frames, bool timing)
        {
            var name = Path.GetFileNameWithoutExtension(path);
            Require(File.Exists(path), "Missing fixture " + path);
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(path));
            // The composition's sprite material reads the test atlas (its cells must match the image's size).
            var atlas = new Texture2D(2, 2);
            var atlasPath = Path.Combine(Path.GetDirectoryName(path), "atlas.png");
            if (File.Exists(atlasPath)) atlas.LoadImage(File.ReadAllBytes(atlasPath));
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", BindingFlags.NonPublic | BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = AtlasIdentity, texture = atlas } });
            var gameObject = new GameObject("CPU sprite GPU parity " + name);
            try
            {
                gameObject.SetActive(false);
                var component = gameObject.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, name + ": configuration failed.");
                gameObject.SetActive(true);
                LiberaFxCpuSpriteGpu.Enabled = true;
                Require(component.Play() == NativeResult.Ok, name + " does not play: " + component.LastError);
                for (var frame = 1; frame <= frames; ++frame)
                    Require(component.AdvancePreview(frame / 60d) == NativeResult.Ok, name + ": advance failed: " + component.LastError);
                LiberaFxCpuParticleRenderInstance renderer = null;
                foreach (var candidate in component.RootRenderScopeForDiagnostics?.CpuRenderersForDiagnostics ??
                             (IReadOnlyList<LiberaFxCpuParticleRenderInstance>)Array.Empty<LiberaFxCpuParticleRenderInstance>())
                    if (candidate.DrawnOnGpu) { renderer = candidate; break; }
                if (renderer == null)
                {
                    Check(false, name + ": no CPU sprite draws through the GPU sprite chain.");
                    return;
                }
                var host = component.PlayingHost;
                // Both paths draw the particles as they are now: the playback's own last draw can be a frame or two
                // older than the simulation it stepped to, and the CPU path below draws the current state.
                UnityEngine.Rendering.AsyncGPUReadback.WaitAllRequests(); // so this update measures the reach (#307)
                renderer.Update(host, null, 0);
                Check(renderer.DrawnOnGpu, name + ": the sprite left the GPU sprite chain.");
                renderer.ReadInstancesForDiagnostics(out var gpuRows, out var gpuChannels);
                // #307: the reach is measured on the GPU; Core's rule over the same instances is the reference
                // (-1 on both: a draw whose bounds do not follow its particles is not measured).
                renderer.ReachForDiagnostics(out var measured, out var reference);
                Debug.Log("OBS " + name + ": reach GPU " + measured + ", Core " + reference);
                Check(reference < 0 ? !timing && measured < 0 : Math.Abs(measured - reference) <= 1e-4 * Math.Max(1, reference),
                    name + ": the GPU measures a reach of " + measured + ", Core " + reference);
                // The same particles on the CPU path.
                LiberaFxCpuSpriteGpu.Enabled = false;
                renderer.Update(host, null, 0);
                Check(!renderer.DrawnOnGpu, name + ": the switch keeps the sprite on the CPU path.");
                renderer.ReadInstancesForDiagnostics(out var cpuRows, out var cpuChannels);
                Compare(name, cpuRows, cpuChannels, gpuRows, gpuChannels);
                if (timing) Time(name, renderer, host);
            }
            finally
            {
                LiberaFxCpuSpriteGpu.Enabled = true;
                Object.DestroyImmediate(gameObject);
                Object.DestroyImmediate(asset);
                Object.DestroyImmediate(bindings);
                Object.DestroyImmediate(atlas);
            }
        }

        static void Compare(string name, Vector4[] cpuRows, Vector4[] cpuChannels, Vector4[] gpuRows, Vector4[] gpuChannels)
        {
            var instances = cpuRows.Length / 4;
            if (!Check(instances > 0 && gpuRows.Length == cpuRows.Length, name + ": CPU " + instances + " instances, GPU " + gpuRows.Length / 4))
                return;
            var worst = 0.0;
            var count = 0;
            string first = null;
            void Lane(int instance, string what, float expected, float actual)
            {
                var difference = Math.Abs(expected - actual) / Math.Max(1.0, Math.Abs(expected));
                worst = Math.Max(worst, difference);
                if (difference <= 2e-4) return;
                if (count++ == 0) first = "instance " + instance + " " + what + ": CPU " + expected + ", GPU " + actual;
            }
            for (var instance = 0; instance < instances; ++instance)
            {
                var b = instance * 4;
                // Rows 0-2 of the instance matrix: columns 0 (x axis), 1 (y axis), 3 (origin); the normal by direction
                // (its length differs between the paths).
                foreach (var column in new[] { 0, 1, 3 })
                    for (var row = 0; row < 3; ++row)
                        Lane(instance, column == 3 ? "origin" : column == 0 ? "x axis" : "y axis", cpuRows[b + row][column], gpuRows[b + row][column]);
                var cpuNormal = new Vector3(cpuRows[b][2], cpuRows[b + 1][2], cpuRows[b + 2][2]).normalized;
                var gpuNormal = new Vector3(gpuRows[b][2], gpuRows[b + 1][2], gpuRows[b + 2][2]).normalized;
                if (cpuNormal != Vector3.zero || gpuNormal != Vector3.zero) Lane(instance, "normal", 1f, Vector3.Dot(cpuNormal, gpuNormal));
                for (var lane = 0; lane < 4; ++lane) Lane(instance, "color", cpuRows[b + 3][lane], gpuRows[b + 3][lane]);
                for (var vector = 0; vector < 4; ++vector)
                    for (var lane = 0; lane < 4; ++lane)
                        Lane(instance, "channel " + (4 + vector * 4 + lane), cpuChannels[b + vector][lane], gpuChannels[b + vector][lane]);
            }
            Debug.Log("OBS " + name + ": instances " + instances + ", worst " + worst.ToString("G3") + ", failures " + count);
            Check(count == 0, name + ": GPU instances differ from the CPU path (" + first + ")");
        }

        // Per-frame time of the renderer's update (read, evaluate or pack, upload) on both paths, the same particles.
        static void Time(string name, LiberaFxCpuParticleRenderInstance renderer, NativeSpawnableHost host)
        {
            const int Frames = 60;
            foreach (var gpu in new[] { false, true })
            {
                LiberaFxCpuSpriteGpu.Enabled = gpu;
                renderer.Update(host, null, 0);
                var clock = Stopwatch.StartNew();
                for (var frame = 0; frame < Frames; ++frame) renderer.Update(host, null, 0);
                GL.Flush();
                Debug.Log("TIMING " + name + " " + (gpu ? "GPU" : "CPU") + " path: " + (clock.Elapsed.TotalMilliseconds / Frames).ToString("F3") +
                    " ms per frame, " + renderer.InstanceCount + " instances");
            }
        }

        static bool Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
            return condition;
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
