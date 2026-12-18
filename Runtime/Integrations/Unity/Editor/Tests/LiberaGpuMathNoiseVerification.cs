using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    public static class LiberaGpuMathNoiseVerification
    {
        [Serializable] sealed class NoiseReference
        {
            public float floatTolerance, finiteDifferenceEpsilon, divergenceTolerance;
            public NoiseCase[] cases;
        }
        [Serializable] sealed class NoiseCase
        {
            public string label;
            public float[] inputPosition, expectedPosition, expectedVelocity, expectedColor, expectedSize;
            public uint seed;
        }
        [Serializable] sealed class MathReference
        {
            public float absoluteTolerance, relativeTolerance;
            public MathCase[] cases;
        }
        [Serializable] sealed class MathCase
        {
            public string kernelId, outputAttribute;
            public float[] inputPosition, inputVelocity, inputColor, expected;
        }

        static string Fixture(string name) => "Assets/LiberaFXGPUValidation/Fixtures/" + name;
        static string Output(string name)
        {
            var directory = Environment.GetEnvironmentVariable("LIBERA_GPU_VERIFICATION_DIR");
            return string.IsNullOrEmpty(directory) ? Path.GetFullPath(name) : Path.Combine(directory, name);
        }
        static void Require(bool condition, string message) { if (!condition) throw new Exception(message); }
        static void Check(float actual, float expected, float absolute, float relative, string label)
        {
            double tolerance = absolute + relative * Math.Abs((double)expected);
            Require(!float.IsNaN(actual) && !float.IsInfinity(actual) &&
                Math.Abs((double)actual - expected) <= tolerance,
                label + ": actual=" + actual + " expected=" + expected + " tolerance=" + tolerance);
        }
        static void CheckVector(Vector4 value, float[] expected, float absolute, float relative, string label)
        {
            for (int i = 0; i < expected.Length; i++) Check(value[i], expected[i], absolute, relative, label + "[" + i + "]");
        }
        static Vector4 Vector(float[] values, float w = 0)
            => new Vector4(values[0], values[1], values[2], values.Length > 3 ? values[3] : w);
        static LiberaGpuParticle Particle(float[] position, uint seed)
            => new LiberaGpuParticle
            {
                positionAge = Vector(position), velocityLifetime = new Vector4(0, 0, 0, 100),
                color = Vector4.one, sizeRotation = new Vector4(1, 1, 0, 0), seed = seed, alive = 1
            };
        [Serializable] sealed class ProbeFlow { public string id, kind, kernelId; }
        [Serializable] sealed class ProbeMetadata { public int capacity; public ProbeFlow[] flow; }
        static TextAsset LoadText(string name)
        {
            var text = AssetDatabase.LoadAssetAtPath<TextAsset>(Fixture(name));
            Require(text != null, "Missing " + name);
            return text;
        }
        // The probe's LGPK packets, exported by LiberaFx.Converter.Gpu.Tests --export as <probe>.<kernel>.lgpk.
        static byte[] Packet(string probe, string kernel)
        {
            var path = Fixture(probe + "." + kernel + ".lgpk");
            Require(File.Exists(path), "Missing " + path);
            return File.ReadAllBytes(path);
        }
        // Runs the probe's simulation flow (Spawn/Update steps, in order) on the shared interpreter.
        static void RunFlow(string probe, LiberaGpuParticle[] particles, Texture[] flowMaps = null)
        {
            var metadata = JsonUtility.FromJson<ProbeMetadata>(LoadText(probe + ".metadata.json").text);
            Require(metadata?.flow != null, probe + " metadata has no flow");
            foreach (var step in metadata.flow)
                if (step.kind == "Spawn" || step.kind == "Update")
                    LiberaGpuInterpreterProbe.Run(Packet(probe, step.kernelId), particles, flowMaps);
        }
        static int Capacity(string probe) => JsonUtility.FromJson<ProbeMetadata>(LoadText(probe + ".metadata.json").text).capacity;

        public static void Run()
        {
            try
            {
                Require(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11, "D3D11 required");
                var noise = JsonUtility.FromJson<NoiseReference>(LoadText("noise.reference.json").text);
                var math = JsonUtility.FromJson<MathReference>(LoadText("math.reference.json").text);
                Require(noise != null && noise.cases != null && math != null && math.cases != null, "Missing numerical references");

                var particles = new LiberaGpuParticle[Capacity("noise")];
                for (int i = 0; i < noise.cases.Length; i++) particles[i] = Particle(noise.cases[i].inputPosition, noise.cases[i].seed);
                RunFlow("noise", particles);
                var indexes = new Dictionary<string, int>();
                for (int i = 0; i < noise.cases.Length; i++)
                {
                    var c = noise.cases[i];
                    var p = particles[i];
                    indexes.Add(c.label, i);
                    Require(p.alive == 1, c.label + " unexpectedly killed");
                    CheckVector(p.positionAge, c.expectedPosition, noise.floatTolerance, 0, c.label + " curl");
                    CheckVector(p.velocityLifetime, c.expectedVelocity, noise.floatTolerance, 0, c.label + " gradient/fbm/turbulence");
                    CheckVector(p.color, c.expectedColor, noise.floatTolerance, 0, c.label + " seed/octaves");
                    CheckVector(p.sizeRotation, c.expectedSize, noise.floatTolerance, 0, c.label + " single octave");
                    Require(Math.Abs(p.velocityLifetime.x) <= 1 && Math.Abs(p.velocityLifetime.y) <= 1 &&
                        p.velocityLifetime.z >= 0 && p.velocityLifetime.z <= 1, c.label + " noise range");
                }
                float divergence = (particles[indexes["divergence_plus_x"]].positionAge.x - particles[indexes["divergence_minus_x"]].positionAge.x +
                    particles[indexes["divergence_plus_y"]].positionAge.y - particles[indexes["divergence_minus_y"]].positionAge.y +
                    particles[indexes["divergence_plus_z"]].positionAge.z - particles[indexes["divergence_minus_z"]].positionAge.z)
                    / (2 * noise.finiteDifferenceEpsilon);
                Require(Math.Abs(divergence) <= noise.divergenceTolerance, "Curl divergence " + divergence);
                Require(Math.Abs(particles[indexes["positive"]].velocityLifetime.x - particles[indexes["seed_one"]].velocityLifetime.x) > .001f,
                    "Gradient noise did not vary with seed");

                particles = new LiberaGpuParticle[Capacity("noiseguards")];
                particles[0] = Particle(new[] { .23f, .41f, .67f }, 7);
                RunFlow("noiseguards", particles);
                Require(particles[0].alive == 1, "Noise guard unexpectedly killed particle");
                CheckVector(particles[0].positionAge, new[] { 0f, 0f, 0f }, 0, 0, "noise guard position");
                CheckVector(particles[0].velocityLifetime, new[] { 0f, 0f, 0f }, 0, 0, "noise guard velocity");
                CheckVector(particles[0].color, new[] { 0f, 0f, 0f, 1f }, 0, 0, "noise guard color");

                var groups = new Dictionary<string, List<MathCase>>();
                foreach (var c in math.cases)
                {
                    if (!groups.TryGetValue(c.kernelId, out var group)) groups.Add(c.kernelId, group = new List<MathCase>());
                    group.Add(c);
                }
                foreach (var pair in groups)
                {
                    particles = new LiberaGpuParticle[Capacity("math")];
                    for (int i = 0; i < pair.Value.Count; i++)
                    {
                        var c = pair.Value[i];
                        particles[i] = Particle(c.inputPosition, 0);
                        particles[i].velocityLifetime = Vector(c.inputVelocity, 100);
                        particles[i].color = Vector(c.inputColor);
                    }
                    LiberaGpuInterpreterProbe.Run(Packet("math", pair.Key), particles);
                    for (int i = 0; i < pair.Value.Count; i++)
                    {
                        var c = pair.Value[i]; var p = particles[i];
                        Require(p.alive == 1, c.kernelId + " unexpectedly killed particle " + i);
                        var value = c.outputAttribute == "Color" ? p.color :
                            c.outputAttribute == "Position" ? p.positionAge :
                            c.outputAttribute == "Rotation" ? new Vector4(p.sizeRotation.z, 0, 0, 0) :
                            throw new Exception("Unknown math output attribute " + c.outputAttribute);
                        CheckVector(value, c.expected, math.absoluteTolerance, math.relativeTolerance, c.kernelId + " case " + i);
                    }
                }
                VerifyFlowMap();
                File.WriteAllText(Output("math-noise-verification.txt"), "PASS\nUnity: " + Application.unityVersion +
                    "\nDevice: " + SystemInfo.graphicsDeviceName + "\nAPI: " + SystemInfo.graphicsDeviceType +
                    "\nNoise cases: " + noise.cases.Length + "\nMath cases: " + math.cases.Length +
                    "\nMath kernels: " + groups.Count + "\nNoise guards: passed\nCurl divergence: " + divergence +
                    "\nFlowMap UV, world axes, bilinear filtering and clamping: passed\n");
                EditorApplication.Exit(0);
            }
            catch (Exception e)
            {
                File.WriteAllText(Output("math-noise-verification.txt"), "FAIL\n" + e);
                Debug.LogException(e);
                EditorApplication.Exit(1);
            }
        }

        private static void VerifyFlowMap()
        {
            var field = new Texture2D(2, 2, TextureFormat.RGBA32, false, true)
            {
                filterMode = FilterMode.Point,
                wrapMode = TextureWrapMode.Repeat
            };
            try
            {
                field.SetPixels(new[] { Color.red, Color.green, Color.black, Color.white });
                field.Apply();
                var inputs = new[]
                {
                    new[] { -.5f, -2f, .8f }, new[] { -.5f, 2f, -.8f },
                    new[] { -.5f, 0f, .8f }, new[] { .5f, .5f, -.8f }
                };
                var expected = new[]
                {
                    new[] { -1f, 1f, 0f, 100f }, new[] { 1f, -1f, 0f, 100f },
                    new[] { 0f, 0f, 0f, 100f }, new[] { 1f, 1f, 0f, 100f }
                };
                var particles = new LiberaGpuParticle[Capacity("flowmap")];
                for (var index = 0; index < inputs.Length; ++index)
                {
                    particles[index] = Particle(inputs[index], (uint)index);
                }
                RunFlow("flowmap", particles, new Texture[] { field });
                for (var index = 0; index < inputs.Length; ++index)
                {
                    Require(particles[index].alive == 1, "FlowMap unexpectedly killed particle " + index);
                    CheckVector(particles[index].velocityLifetime, expected[index], .02f, 0, "FlowMap world case " + index);
                    CheckVector(particles[index].sizeRotation, new[] { -1f, -1f }, .02f, 0, "FlowMap UV case " + index);
                }
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(field);
            }
        }
    }
}
