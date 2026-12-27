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
    /// "particles-stop-sets.lfxp" is the same for the Point Sets that they publish.
    /// "fluid-placed.lfxp" has a Fluid 2D and a Fluid 3D away from the origin: a Field finds them where they stand from the first step.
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
                Paused(directory, "fluid-stop-grid", Grids);
                Paused(directory, "fluid-stop-points", Points);
                Late(directory);
                Placed(directory, 2);
                Placed(directory, 0);
                Growing(directory);
                Check(directory, "fluid-stop-grid", 2, Grids);
                Check(directory, "fluid-stop-points", 1, Points);
                Check(directory, "particles-stop-points", 1, ParticlePoints);
                Check(directory, "particles-stop-grid", 1, ParticleGrids);
                // The Crystal counts itself and the one point of the GPU particles; the reader of the Particle Field is inside them.
                Seen(directory, "particles-stop-points", value => value == 2, value => value == 1);
                Seen(directory, "particles-stop-grid", value => value > .01, value => value == 0);
                Require(Sets(directory, 1) & Sets(directory, 10), "particles-stop-sets: nothing of what it was before comes back");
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

        static GameObject Play(string directory, string name, int tier = 2)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bytes = File.ReadAllBytes(Path.Combine(directory, name + ".lfxp"));
            asset.SetPackageBytes(bytes);
            var bindings = LiberaPerViewVerification.GpuBindings(bytes) ?? ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var owner = new GameObject(name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            LiberaFxQuality.Tier = tier;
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

        // While no time passes, a fluid asks for nothing: only what was on its way arrives.
        static void Paused(string directory, string name, Func<int[]> received)
        {
            var owner = Play(directory, name);
            int[] After(int frames, double delta)
            {
                for (var frame = 0; frame < frames; ++frame)
                {
                    Step(2, delta);
                    AsyncGPUReadback.WaitAllRequests();
                }
                return received();
            }
            After(10, 1 / 60d);
            var paused = After(5, 0);
            var after = After(10, 0);
            var again = After(10, 1 / 60d);
            Debug.Log($"{name}: received {Text(paused)} before, {Text(after)} after a pause, {Text(again)} later");
            Require(paused.All(number => number > 0) && after.SequenceEqual(paused), $"{name}: nothing is read back while the effect is paused");
            Require(again.Zip(after, (now, before) => now > before).All(more => more), $"{name}: it goes on after the pause");
            effect.Stop();
            UnityEngine.Object.DestroyImmediate(owner);
        }

        // A fluid that is born between two frames steps the rest of its first frame, not all of it.
        static void Late(string directory)
        {
            var owner = Play(directory, "fluid-late");
            for (var frame = 0; frame < 20; ++frame) Step(2);
            var times = effect.GroupFluidsForDiagnostics().Select(fluid => fluid.SimulationTime)
                .Concat(effect.GroupVolumesForDiagnostics().Select(volume => volume.SimulationTime)).ToArray();
            Debug.Log($"fluid-late: the fluids have simulated {string.Join(", ", times)} s");
            Require(times.Length == 2 && times.All(seconds => Math.Abs(seconds - (20 / 60d - .108)) < .001),
                $"fluid-late: they simulate from their birth on: {string.Join(", ", times)}");
            effect.Stop();
            UnityEngine.Object.DestroyImmediate(owner);
        }

        // #574: Inside in the first steps, before any grid came back, and on Low without one: 1 in each fluid, 0 at the origin.
        static void Placed(string directory, int tier)
        {
            const string name = "fluid-placed";
            var owner = Play(directory, name, tier);
            var readers = File.ReadAllText(Path.Combine(directory, name + ".txt")).Trim().Split(' ').Select(id => new NativeSignal(id).Id).ToArray();
            for (var frame = 0; frame < 5; ++frame)
            {
                Step(tier);
                var inside = readers.Select(reader => effect.InspectCpuParticle(reader, 0, out var particle) == NativeResult.Ok ? particle.ColorA : -1).ToArray();
                Debug.Log($"{name}, tier {tier}, step {frame + 1}: inside {string.Join(" ", inside)}, received {Text(Grids())}");
                Require(inside.SequenceEqual(new[] { 1f, 1f, 0f }),
                    $"{name}: step {frame + 1} on tier {tier} finds the flat fluid, the volume, and nothing at the origin: {string.Join(" ", inside)}");
            }
            effect.Stop();
            UnityEngine.Object.DestroyImmediate(owner);
        }

        // #590: a Fluid 3D with the size of its owner, which grows from scale 0, shrinks to 0 and grows again. The effect goes on, and so does the fluid.
        static void Growing(string directory)
        {
            const string name = "fluid-growing";
            var owner = Play(directory, name);
            var reader = new NativeSignal(File.ReadAllText(Path.Combine(directory, name + ".txt")).Trim()).Id;
            for (var frame = 1; frame <= 93; ++frame)
            {
                // 0 until 0.25 s, 1 around 0.5 s, 0 from 0.75 to 1.25 s, 1 around 1.5 s.
                owner.transform.localScale = Vector3.one * Mathf.Clamp01(-4 * Mathf.Cos(2 * Mathf.PI * frame / 60));
                Step(2);
                AsyncGPUReadback.WaitAllRequests();
                if (frame != 12 && frame != 33 && frame != 63 && frame != 93) continue; // 0.2, 0.55, 1.05 and 1.55 s
                Require(effect.InspectCpuParticle(reader, 0, out var particle) == NativeResult.Ok, name + ": the reader can be read.");
                var simulated = effect.RootVolumesForDiagnostics.Single().SimulationTime;
                Debug.Log($"{name}, step {frame}: inside {particle.ColorA}, simulated {simulated:F3} s");
                Require(particle.ColorA == (frame == 33 || frame == 93 ? 1 : 0), $"{name}: a Field finds the fluid only while it has a volume (step {frame}): {particle.ColorA}");
                Require(Math.Abs(simulated - frame / 60d) < .001, $"{name}: the fluid is simulated on while it has none (step {frame}): {simulated}");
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

        // The points, the lines and the events that GPU particles publish as Point Sets, as a particle of the CPU and one of the GPU count them:
        // 16 of each while they are on, none from the moment they are off (the CPU: one frame later), as none is born again.
        static bool Sets(string directory, int frames)
        {
            const string name = "particles-stop-sets";
            var owner = Play(directory, name);
            var reader = new NativeSignal(File.ReadAllText(Path.Combine(directory, name + ".txt")).Trim()).Id;
            var watch = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>(true).Single(gpu => gpu.PointSetPublishCount == 0);
            var seen = new LiberaGpuParticle[watch.Capacity];
            string Counts(int tier)
            {
                Step(tier);
                AsyncGPUReadback.WaitAllRequests();
                Require(effect.InspectCpuParticle(reader, 0, out var particle) == NativeResult.Ok, name + ": the reader can be read.");
                watch.ReadbackForDiagnostics(seen);
                return $"{particle.ColorR:0} {particle.ColorG:0} {particle.ColorB:0} / {seen[0].Color.x:0} {seen[0].Color.y:0} {seen[0].Color.z:0}";
            }
            var counts = "";
            for (var frame = 0; frame < 30; ++frame) counts = Counts(2);
            Step(2); // asks for the read-back that is late
            var off = Enumerable.Range(0, frames).Select(_ => Counts(0)).ToArray();
            var on = Enumerable.Range(0, 20).Select(_ => Counts(2)).ToArray();
            Debug.Log($"{name}, the points, lines and events of the CPU / the GPU: on {counts}; off {string.Join(", ", off)}; on again {string.Join(", ", on)}");
            Require(counts == "16 16 16 / 16 16 16", $"{name}: all are read while they are on: {counts}");
            effect.Stop();
            UnityEngine.Object.DestroyImmediate(owner);
            return off[0].EndsWith("/ 0 0 0") && off.Skip(1).Concat(on).All(value => value == "0 0 0 / 0 0 0");
        }

        static void Step(int tier, double delta = 1 / 60d)
        {
            LiberaFxQuality.Tier = tier;
            Require(effect.AdvancePreview(time += delta) == NativeResult.Ok, "Advance: " + effect.LastError);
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
