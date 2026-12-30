using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    public static class LiberaGpuScopedVerification
    {
        private static string Fixture(string file)
        {
            var path = "Assets/LiberaFXGPUValidation/Fixtures/" + file;
            return File.Exists(path) ? path : "Assets/Fixtures/" + file;
        }

        private static string OutputPath()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERA_GPU_VERIFICATION_DIR");
            return string.IsNullOrEmpty(directory)
                ? Path.GetFullPath("spawnable-gpu-verification.txt")
                : Path.Combine(directory, "spawnable-gpu-verification.txt");
        }

        [MenuItem("LiberaFx/Verify scoped GPU runtime")]
        public static void Run()
        {
            GameObject firstObject = null;
            GameObject secondObject = null;
            GameObject thirdObject = null;
            Material material = null;
            var code = 1;
            try
            {
                Require(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11,
                    "D3D11 graphics are required for scoped GPU verification.");
                var program = LiberaGpuProgram.Parse(File.ReadAllBytes(Fixture("Emitter.lfxgpu")));
                var shader = Shader.Find("Libera/Sprite");
                Require(shader != null && shader.isSupported, "Missing supported sprite shader.");
                material = new Material(shader) { enableInstancing = true };
                // A sprite's textures come through its material; the program declares no simulation texture.
                var bindings = Array.Empty<LiberaGpuTextureBinding>();

                firstObject = new GameObject("LiberaFX Spawnable GPU scope A");
                secondObject = new GameObject("LiberaFX Spawnable GPU scope B");
                var first = firstObject.AddComponent<LiberaGpuParticleRuntime>();
                var second = secondObject.AddComponent<LiberaGpuParticleRuntime>();
                var rejected = false;
                try
                {
                    first.ConfigureForSpawnable(program, material,
                        new[] { new LiberaGpuTextureBinding { resourceId = "undeclared", texture = Texture2D.whiteTexture } }, 1, 10);
                }
                catch (ArgumentException) { rejected = true; }
                Require(rejected && !first.IsConfigured,
                    "An undeclared GPU texture binding was not rejected before allocating a scope.");
                rejected = false;
                try
                {
                    first.ConfigureForSpawnable(program, material, bindings, 1, float.NaN);
                }
                catch (ArgumentOutOfRangeException) { rejected = true; }
                Require(rejected && !first.IsConfigured,
                    "Invalid per-scope spawn rate was not rejected before allocating a scope.");
                first.ConfigureForSpawnable(program, material, bindings, 0x12345678, 10);
                second.ConfigureForSpawnable(program, material, bindings, 0x87654321, 10);
                first.StartSimulation();
                second.StartSimulation();

                first.StepSpawnable(.05f, Vector3.zero);
                var firstParticles = new LiberaGpuParticle[first.Capacity];
                first.ReadbackForDiagnostics(firstParticles);
                Require(CountAlive(firstParticles) == 0,
                    "The first half of a fractional spawn interval created a particle.");
                first.StepSpawnable(.05f, Vector3.zero);
                first.ReadbackForDiagnostics(firstParticles);
                Require(CountAlive(firstParticles) == 1,
                    "Per-scope fractional spawn progress did not carry across steps.");

                second.StepSpawnable(.2f, Vector3.zero);
                var secondParticles = new LiberaGpuParticle[second.Capacity];
                second.ReadbackForDiagnostics(secondParticles);
                Require(CountAlive(secondParticles) == 2,
                    "The second scope did not spawn independently.");
                // A particle does not age in the step of its birth (#562), so each scope takes one more.
                first.StepSpawnable(.1f, Vector3.zero);
                first.ReadbackForDiagnostics(firstParticles);
                second.StepSpawnable(.2f, Vector3.zero);
                second.ReadbackForDiagnostics(secondParticles);
                Require(secondParticles[0].Age > firstParticles[0].Age,
                    "GPU age was not isolated to each owning scope's local time.");
                // #213 (docs/design/shared-random.md): the instance seed (EmitterSeed) mixes with the program Seed (1 here)
                // as on the CPU: other instance seeds draw other Seeds, the same instance seed the same, and the value is
                // the CPU's particleSeed(instanceSystemSeed(1, instance seed), id) for the first-born particle (id 1).
                Require(firstParticles[0].Seed != secondParticles[0].Seed,
                    "Separate Spawn events did not seed their GPU scopes independently.");
                thirdObject = new GameObject("LiberaFX Spawnable GPU scope C");
                var third = thirdObject.AddComponent<LiberaGpuParticleRuntime>();
                third.ConfigureForSpawnable(program, material, bindings, 0x12345678, 10);
                third.StartSimulation();
                third.StepSpawnable(.05f, Vector3.zero);
                third.StepSpawnable(.05f, Vector3.zero);
                var thirdParticles = new LiberaGpuParticle[third.Capacity];
                third.ReadbackForDiagnostics(thirdParticles);
                Require(CountAlive(thirdParticles) == 1 && thirdParticles[0].Seed == firstParticles[0].Seed,
                    $"The same instance seed did not give the same particle Seed ({thirdParticles[0].Seed} vs {firstParticles[0].Seed}).");
                Require(firstParticles[0].Seed == CpuParticleSeed(CpuInstanceSystemSeed(1, 0x12345678), 1) &&
                    secondParticles[0].Seed == CpuParticleSeed(CpuInstanceSystemSeed(1, 0x87654321), 1),
                    $"GPU particle Seeds {firstParticles[0].Seed}, {secondParticles[0].Seed} are not the CPU's " +
                    $"{CpuParticleSeed(CpuInstanceSystemSeed(1, 0x12345678), 1)}, {CpuParticleSeed(CpuInstanceSystemSeed(1, 0x87654321), 1)}.");

                File.WriteAllText(OutputPath(),
                    "PASS\nUnity: " + Application.unityVersion +
                    "\nDevice: " + SystemInfo.graphicsDeviceName +
                    "\nAPI: " + SystemInfo.graphicsDeviceType +
                    "\nFractional spawn cursor, independent buffers, local GPU age and per-scope seed (same seed repeats, CPU rule): passed\n");
                code = 0;
            }
            catch (Exception error)
            {
                File.WriteAllText(OutputPath(), "FAIL\n" + error);
                Debug.LogException(error);
            }
            finally
            {
                if (firstObject != null) LiberaFxEditModeEffects.Destroy(firstObject); // edit mode calls no OnDestroy
                if (secondObject != null) LiberaFxEditModeEffects.Destroy(secondObject);
                if (thirdObject != null) LiberaFxEditModeEffects.Destroy(thirdObject);
                if (material != null) UnityEngine.Object.DestroyImmediate(material);
            }
            LiberaVerification.End(code);
        }

        // The CPU's rule (Core/Source/Math/LbRandomMath.h), written out so the GPU is checked against it.
        private static uint Mix(uint x)
        {
            unchecked
            {
                x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; return x ^ (x >> 16);
            }
        }
        private static uint Word(uint seed, uint sample, uint stream) =>
            unchecked(Mix(seed ^ Mix(sample + 0x9e3779b9u) ^ Mix(stream + 0x85ebca6bu)));
        private static uint CpuInstanceSystemSeed(uint systemSeed, uint instanceSeed) => Word(systemSeed, instanceSeed, 0x494e5354u);
        private static uint CpuParticleSeed(uint systemSeed, uint id) => Word(systemSeed, id, 0x53454544u) >> 8;

        private static int CountAlive(LiberaGpuParticle[] particles)
        {
            var count = 0;
            foreach (var particle in particles)
                if (particle.Alive) ++count;
            return count;
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
