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
                Position = Vector(position), Lifetime = 100,
                Color = Vector4.one, Size = Vector2.one, Seed = seed, Alive = true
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
                    Require(p.Alive, c.label + " unexpectedly killed");
                    CheckVector(p.Position, c.expectedPosition, noise.floatTolerance, 0, c.label + " curl");
                    CheckVector(p.Velocity, c.expectedVelocity, noise.floatTolerance, 0, c.label + " gradient/fbm/turbulence");
                    CheckVector(p.Color, c.expectedColor, noise.floatTolerance, 0, c.label + " seed/octaves");
                    CheckVector(p.Size, c.expectedSize, noise.floatTolerance, 0, c.label + " single octave");
                    Require(Math.Abs(p.Velocity.x) <= 1 && Math.Abs(p.Velocity.y) <= 1 &&
                        p.Velocity.z >= 0 && p.Velocity.z <= 1, c.label + " noise range");
                }
                float divergence = (particles[indexes["divergence_plus_x"]].Position.x - particles[indexes["divergence_minus_x"]].Position.x +
                    particles[indexes["divergence_plus_y"]].Position.y - particles[indexes["divergence_minus_y"]].Position.y +
                    particles[indexes["divergence_plus_z"]].Position.z - particles[indexes["divergence_minus_z"]].Position.z)
                    / (2 * noise.finiteDifferenceEpsilon);
                Require(Math.Abs(divergence) <= noise.divergenceTolerance, "Curl divergence " + divergence);
                Require(Math.Abs(particles[indexes["positive"]].Velocity.x - particles[indexes["seed_one"]].Velocity.x) > .001f,
                    "Gradient noise did not vary with seed");

                particles = new LiberaGpuParticle[Capacity("noiseguards")];
                particles[0] = Particle(new[] { .23f, .41f, .67f }, 7);
                RunFlow("noiseguards", particles);
                Require(particles[0].Alive, "Noise guard unexpectedly killed particle");
                CheckVector(particles[0].Position, new[] { 0f, 0f, 0f }, 0, 0, "noise guard position");
                CheckVector(particles[0].Velocity, new[] { 0f, 0f, 0f }, 0, 0, "noise guard velocity");
                CheckVector(particles[0].Color, new[] { 0f, 0f, 0f, 1f }, 0, 0, "noise guard color");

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
                        particles[i].Velocity = Vector(c.inputVelocity);
                        particles[i].Lifetime = c.inputVelocity.Length > 3 ? c.inputVelocity[3] : 100;
                        particles[i].Color = Vector(c.inputColor);
                    }
                    LiberaGpuInterpreterProbe.Run(Packet("math", pair.Key), particles);
                    for (int i = 0; i < pair.Value.Count; i++)
                    {
                        var c = pair.Value[i]; var p = particles[i];
                        Require(p.Alive, c.kernelId + " unexpectedly killed particle " + i);
                        var value = c.outputAttribute == "Color" ? p.Color :
                            c.outputAttribute == "Position" ? (Vector4)p.Position :
                            c.outputAttribute == "Rotation" ? new Vector4(p.Rotation, 0, 0, 0) :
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
                LiberaVerification.End(0);
            }
            catch (Exception e)
            {
                File.WriteAllText(Output("math-noise-verification.txt"), "FAIL\n" + e);
                Debug.LogException(e);
                LiberaVerification.End(1);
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
                    new[] { -1f, 1f, 0f }, new[] { 1f, -1f, 0f },
                    new[] { 0f, 0f, 0f }, new[] { 1f, 1f, 0f }
                };
                var particles = new LiberaGpuParticle[Capacity("flowmap")];
                for (var index = 0; index < inputs.Length; ++index)
                {
                    particles[index] = Particle(inputs[index], (uint)index);
                }
                RunFlow("flowmap", particles, new Texture[] { field });
                for (var index = 0; index < inputs.Length; ++index)
                {
                    Require(particles[index].Alive, "FlowMap unexpectedly killed particle " + index);
                    CheckVector(particles[index].Velocity, expected[index], .02f, 0, "FlowMap world case " + index);
                    Require(Math.Abs(particles[index].Lifetime - 100f) <= .02f, "FlowMap changed the lifetime of particle " + index);
                    CheckVector(particles[index].Size, new[] { -1f, -1f }, .02f, 0, "FlowMap UV case " + index);
                }
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(field);
            }
        }
    }
}
