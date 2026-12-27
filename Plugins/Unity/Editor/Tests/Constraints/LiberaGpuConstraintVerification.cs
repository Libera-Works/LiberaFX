using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Constraint System on GPU particles (#108 stage 1, docs/design/constraints.md), same expectations as Unreal's
    /// Libera.Runtime.GpuConstraints. Each fixture spawns every particle in one burst (slot = spawn id) and steps at
    /// 1/60 s through the Shader SDK gpu-constraint kernels (Resources/LiberaGpuConstraint.compute):
    ///   gpu-constraint-rope:  4 strands of 8 along +X (0.1 apart, strands 0.5 apart in Z), the first of each pinned,
    ///                         gravity; after 120 steps the pins are where they spawned, every link is within 8% of 0.1,
    ///                         the free ends hang below -0.3 and the strands stay apart.
    ///   gpu-constraint-cloth: 8 x 8 Custom Topology grid with bend in the XY plane, top row pinned; links within 12% after 120 steps
    ///                         (the pinned row's vertical links included: every engine spawns on Play, #224).
    ///   gpu-constraint-break: 4 pairs, the second of each pushed +X; the link (from the first step) breaks in step 3 and after 11 steps the pushed
    ///                         particle is at x = 1.0.
    ///   gpu-constraint-rules: a rope of 4 pinned at particle 0 with 4 substeps (links within 8%), and particle 4
    ///                         without a live link (InvMass 0, drifting +X at 1 m/s, Damping 0.5): after 30 steps its
    ///                         velocity is still (1, 0, 0), as the CPU solver leaves it.
    ///   gpu-constraint-ball:  a rope of 8 pinned at particle 0 falls over a Sphere shape (0.2, -0.3, 0), radius 0.15, with
    ///                         Collide radius 0.02: after 120 steps it lies on it and links stay within 8%.
    ///   gpu-constraint-two:   the rope of -ball with a second Topology and Constraint below the first, whose Plane shape is a floor at
    ///                         y = -0.4: after 120 steps the end lies on it, and links stay within 10%.
    /// The managed twin in Converter/Gpu.Tests/ConstraintTests.cs computes the same numbers.
    /// Fixtures: CommentImageSmokeTests --gpu-constraint-fixtures DIR; set LIBERAFX_UNITY_GPU_CONSTRAINT_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuConstraintVerification.Run in a dedicated project (no -quit); it exits the
    /// Editor and writes gpu-constraint-verification.txt beside Assets.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuConstraintVerification
    {
        const string Key = "LiberaGpuConstraintVerification.Active";
        const double Step = 1.0 / 60;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-constraint-verification.txt");

        static LiberaGpuConstraintVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_GPU_CONSTRAINT_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_GPU_CONSTRAINT_FIXTURES.");
                var report = VerifyRope(Play(directory, "gpu-constraint-rope", 120, 32)) +
                    VerifyCloth(Play(directory, "gpu-constraint-cloth", 120, 64)) +
                    VerifyBreak(Play(directory, "gpu-constraint-break", 11, 8)) +
                    VerifyRules(Play(directory, "gpu-constraint-rules", 30, 5)) +
                    VerifyBall(Play(directory, "gpu-constraint-ball", 120, 8)) +
                    VerifyTwo(Play(directory, "gpu-constraint-two", 120, 8));
                Require(LiberaGpuWork.LateLoads == "", "These shaders loaded in a step, not when the effect was made:" + LiberaGpuWork.LateLoads);
                File.WriteAllText(ResultPath, report + "PASS: Unity GPU constraints match Unreal\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        // Plays a fixture for `steps` manual 1/60 s frames and reads back the first `count` particles.
        static LiberaGpuParticle[] Play(string directory, string name, int steps, int count)
        {
            var node = File.ReadAllText(Path.Combine(directory, name + ".node.txt")).Trim();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms",
                System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
            // Burst only: the fixtures author spawn rate 0 (the binding rate is used only without an authored one).
            field.SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = node, spawnRate = 0, sizeScale = 1 } });
            var bytes = File.ReadAllBytes(Path.Combine(directory, name + ".lfxp"));
            bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject("GPU constraints " + name);
            try
            {
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, name + " configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, name + " play: " + effect.LastError);
                for (var step = 1; step <= steps; ++step)
                    Require(effect.AdvancePreview(step * Step) == NativeResult.Ok, name + " step " + step + ": " + effect.LastError);
                Require(string.IsNullOrEmpty(effect.LastError), name + " error: " + effect.LastError);
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, name + " runs one GPU Particle.");
                Require(gpu[0].HasConstraints, name + " has the constraint solver.");
                Require(gpu[0].Capacity >= count, name + " capacity " + gpu[0].Capacity + " holds " + count + " particles.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                for (var index = 0; index < count; ++index)
                    Require(particles[index].Alive, name + " particle " + index + " is alive.");
                effect.Stop();
                return particles;
            }
            finally
            {
                UnityEngine.Object.Destroy(owner);
            }
        }

        static Vector3 Position(LiberaGpuParticle[] particles, int index) =>
            particles[index].Position;

        static float Stretch(LiberaGpuParticle[] particles, int a, int b) =>
            Mathf.Abs(Vector3.Distance(Position(particles, a), Position(particles, b)) - 0.1f) / 0.1f;

        static string VerifyRope(LiberaGpuParticle[] particles)
        {
            var worst = 0f;
            var report = "rope:";
            for (var strand = 0; strand < 4; ++strand)
            {
                var pin = Position(particles, strand * 8);
                var end = Position(particles, strand * 8 + 7);
                report += $" pin {strand} {pin.x:F5},{pin.y:F5},{pin.z:F5} end y {end.y:F4};";
                Require(Vector3.Distance(pin, new Vector3(0, 0, strand * 0.5f)) < 1e-4f, $"Rope pin {strand} stays at its spawn position: " + report);
                Require(end.y < -0.3f, $"Rope end {strand} hangs: " + report);
                for (var link = 0; link < 7; ++link) worst = Mathf.Max(worst, Stretch(particles, strand * 8 + link, strand * 8 + link + 1));
            }
            report += $" worst link {worst * 100:F2}%\n";
            Require(worst < 0.08f, "Rope links stay within 8% of rest: " + report);
            Require(Mathf.Abs(Position(particles, 7).z - Position(particles, 8).z) > 0.4f, "Strands do not join: " + report);
            return report;
        }

        static string VerifyCloth(LiberaGpuParticle[] particles)
        {
            var worst = 0f;
            var report = "cloth:";
            for (var index = 0; index < 64; ++index)
            {
                var column = index % 8;
                if (index < 8)
                    Require(Vector3.Distance(Position(particles, index), new Vector3(column * 0.1f, 0, 0)) < 1e-4f,
                        $"Cloth top row {index} stays pinned ({Position(particles, index)}).");
                if (column < 7) worst = Mathf.Max(worst, Stretch(particles, index, index + 1));
                if (index + 8 < 64) worst = Mathf.Max(worst, Stretch(particles, index, index + 8));
            }
            report += $" worst link {worst * 100:F2}%, corner {Position(particles, 63)}\n";
            Require(worst < 0.12f, "Cloth links stay within 12% of rest: " + report);
            return report;
        }

        static string VerifyBreak(LiberaGpuParticle[] particles)
        {
            var report = "break:";
            for (var pair = 0; pair < 4; ++pair)
            {
                var pin = Position(particles, pair * 2);
                var pushed = Position(particles, pair * 2 + 1);
                report += $" pair {pair} pin {pin.x:F5},{pin.y:F5},{pin.z:F5} pushed x {pushed.x:F5};";
                Require(Vector3.Distance(pin, new Vector3(0, 0, pair * 0.5f)) < 1e-4f, $"Break pin {pair} stays put: " + report);
                Require(Mathf.Abs(pushed.x - 1.0f) < 1e-3f, $"Pair {pair} broke and moved freely: " + report);
            }
            return report + "\n";
        }

        static string VerifyRules(LiberaGpuParticle[] particles)
        {
            var worst = 0f;
            for (var link = 0; link < 3; ++link) worst = Mathf.Max(worst, Stretch(particles, link, link + 1));
            var lone = Position(particles, 4);
            var velocity = particles[4].Velocity;
            var report = $"rules: worst link {worst * 100:F3}%, lone particle x {lone.x:F5} v {velocity.x:F6},{velocity.y:F6},{velocity.z:F6}\n";
            Require(Vector3.Distance(Position(particles, 0), Vector3.zero) < 1e-4f, "Rules pin stays put: " + report);
            Require(worst < 0.08f, "Substepped rope links stay within 8% of rest: " + report);
            Require(Mathf.Abs(velocity.x - 1f) < 1e-4f && Mathf.Abs(velocity.y) < 1e-6f && Mathf.Abs(velocity.z) < 1e-6f,
                "A particle without links keeps its Update velocity: " + report);
            Require(lone.x > 0.45f && lone.x < 0.55f, "A particle without links drifts with Update: " + report);
            return report;
        }

        static string VerifyBall(LiberaGpuParticle[] particles)
        {
            float worst = 0f, nearest = float.MaxValue;
            for (var index = 1; index < 8; ++index)
            {
                nearest = Mathf.Min(nearest, Vector3.Distance(Position(particles, index), new Vector3(0.2f, -0.3f, 0)) - 0.17f);
                worst = Mathf.Max(worst, Stretch(particles, index - 1, index));
            }
            var report = $"ball: nearest {nearest:F5}, worst link {worst * 100:F3}%, end {Position(particles, 7)}\n";
            Require(Vector3.Distance(Position(particles, 0), Vector3.zero) < 1e-4f, "Ball pin stays put: " + report);
            Require(nearest > -1e-3f && nearest < 1e-2f, "The rope lies on the ball: " + report);
            Require(worst < 0.08f, "Links over the ball stay within 8% of rest: " + report);
            return report;
        }

        static string VerifyTwo(LiberaGpuParticle[] particles)
        {
            float worst = 0f, lowest = 0f;
            for (var index = 1; index < 8; ++index)
            {
                lowest = Mathf.Min(lowest, Position(particles, index).y);
                worst = Mathf.Max(worst, Stretch(particles, index - 1, index));
            }
            var report = $"two: lowest {lowest:F5}, worst link {worst * 100:F3}%, end {Position(particles, 7)}\n";
            Require(Vector3.Distance(Position(particles, 0), Vector3.zero) < 1e-4f, "The pin of two Constraints stays put: " + report);
            Require(lowest > -0.4005f && Position(particles, 7).y < -0.39f, "The floor of the lower Constraint holds the end: " + report);
            Require(worst < 0.1f, "Links of two Constraints stay within 10% of rest: " + report);
            return report;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
