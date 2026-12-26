using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #549: a fluid that was off begins anew, so nobody on the CPU may get what it was before, as Unreal's
    /// Libera.Runtime.FluidOffAndOn and Godot's fluid_off_on_smoke. "fluid-stop-grid.lfxp" has a Fluid 2D and a Fluid 3D whose grids
    /// a Field reads, "fluid-stop-points.lfxp" a Fluid 3D whose dense cells World Fields collect; in both the fluids are off on Low.
    /// "particles-stop-points.lfxp" and "particles-stop-grid.lfxp" are the same for GPU particles that World Fields collect and that a
    /// Particle Field gathers; they are born once, so the CPU may read nothing of them from the moment they are off.
    /// The step before the fluid goes off asks for a read-back, which is fetched only after that. Fixtures: CommentImageSmokeTests
    /// --world-field-fixtures DIR; set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES=DIR. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaFluidOffAndOnVerification
    {
        const int Rounds = 3;
        static LiberaFxEffect effect;
        static double time;

        public static void Run()
        {
            Exception failure = null;
            var tier = LiberaFxQuality.Tier;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_WORLD_FIELD_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES.");
                Check(directory, "fluid-stop-grid", 2, Grids);
                Check(directory, "fluid-stop-points", 1, Points);
                Check(directory, "particles-stop-points", 1, ParticlePoints);
                Check(directory, "particles-stop-grid", 1, ParticleGrids);
                // The Crystal counts itself and the one point of the GPU particles; the reader of the Particle Field is inside them.
                Seen(directory, "particles-stop-points", value => value == 2, value => value == 1);
                Seen(directory, "particles-stop-grid", value => value > .01, value => value == 0);
                Debug.Log("PASS: a Unity fluid that is off and on again gives the CPU nothing old");
            }
            catch (Exception error)
            {
                failure = error;
                Debug.LogException(error);
            }
            LiberaFxQuality.Tier = tier;
            if (effect) UnityEngine.Object.DestroyImmediate(effect.gameObject);
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static GameObject Play(string directory, string name)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bytes = File.ReadAllBytes(Path.Combine(directory, name + ".lfxp"));
            asset.SetPackageBytes(bytes);
            var bindings = LiberaPerViewVerification.GpuBindings(bytes) ?? ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var owner = new GameObject(name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            LiberaFxQuality.Tier = 2;
            Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok,
                name + ": configure: " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, name + " plays: " + effect.LastError);
            time = 0;
            return owner;
        }

        static void Check(string directory, string name, int count, Func<int[]> received)
        {
            var owner = Play(directory, name);
            for (var round = 0; round < Rounds; ++round)
            {
                var first = received();
                for (var frame = 0; frame < 10; ++frame)
                {
                    Step(2);
                    AsyncGPUReadback.WaitAllRequests();
                }
                var on = received();
                Require(on.Length == count && on.All(number => number > 0), $"{name}: {count} fluids are read: {Text(on)}");
                Require(on.Zip(first, (now, before) => now > before).All(more => more), $"{name}: it is read back while it is on: {Text(first)}, then {Text(on)}");
                Step(2); // asks for the read-back that is late
                Step(0);
                AsyncGPUReadback.WaitAllRequests();
                Step(2);
                var early = received();
                Debug.Log($"{name}, round {round}: {Text(on)} received while on, {Text(early)} when it was off and on again");
                Require(early.SequenceEqual(on), $"{name}: nothing of what it was before comes back: {Text(on)}, then {Text(early)}");
            }
            effect.Stop();
            UnityEngine.Object.DestroyImmediate(owner);
        }

        // What a particle of the CPU reads: the GPU particles while they are on, nothing of them while they are off and after that, as none is
        // born again.
        static void Seen(string directory, string name, Func<double, bool> with, Func<double, bool> without)
        {
            var owner = Play(directory, name);
            var reader = new NativeSignal(File.ReadAllText(Path.Combine(directory, name + ".txt")).Trim()).Id;
            foreach (var (tier, frames, on, every) in new[] { (2, 10, true, false), (0, 2, false, false), (2, 10, false, true) })
                for (var frame = 0; frame < frames; ++frame)
                {
                    Step(tier);
                    AsyncGPUReadback.WaitAllRequests();
                    if (!every && frame < frames - 1) continue;
                    Require(effect.InspectCpuParticle(reader, 0, out var particle) == NativeResult.Ok, name + ": the reader can be read.");
                    Require((on ? with : without)(particle.ColorA), $"{name}: the CPU reads {particle.ColorA} on tier {tier}, frame {frame}");
                }
            effect.Stop();
            UnityEngine.Object.DestroyImmediate(owner);
        }

        static void Step(int tier)
        {
            LiberaFxQuality.Tier = tier;
            Require(effect.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance: " + effect.LastError);
        }

        static int[] Grids() => effect.RootFluidsForDiagnostics.Select(fluid => fluid.FluidField)
            .Concat(effect.RootVolumesForDiagnostics.Select(volume => volume.FluidField))
            .Where(field => field != null).Select(field => field.Deliveries).ToArray();

        static int[] Points() => effect.RootVolumesForDiagnostics.Select(volume => volume.FieldReadback)
            .Where(points => points != null).Select(points => points.Deliveries).ToArray();

        static int[] ParticlePoints() => effect.GetComponentsInChildren<LiberaGpuParticleRuntime>(true).Where(gpu => gpu.IsFieldSource)
            .Select(gpu => gpu.FieldPointDeliveries).ToArray();

        static int[] ParticleGrids() => effect.GetComponentsInChildren<LiberaGpuParticleRuntime>(true).Where(gpu => gpu.ParticleFieldCount != 0)
            .Select(gpu => gpu.ParticleFieldGather(0).Deliveries).ToArray();

        static string Text(int[] counts) => string.Join(" ", counts);

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
    }
}
