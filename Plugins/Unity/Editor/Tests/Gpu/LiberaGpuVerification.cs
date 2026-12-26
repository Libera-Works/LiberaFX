using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    public static class LiberaGpuVerification
    {
        static string Fixture(string file)
        {
            string path = "Assets/LiberaFXGPUValidation/Fixtures/" + file;
            return File.Exists(path) ? path : "Assets/Fixtures/" + file;
        }
        static string Output(string file)
        {
            string directory = Environment.GetEnvironmentVariable("LIBERA_GPU_VERIFICATION_DIR");
            return string.IsNullOrEmpty(directory) ? Path.GetFullPath(file) : Path.Combine(directory, file);
        }
        static void Require(bool value, string message) { if (!value) throw new Exception(message); }
        static void Near(float actual, float expected, string message)
        {
            Require(Math.Abs(actual - expected) < .002f, message + ": " + actual + " expected " + expected);
        }

        const string SpawnStep = "{\"id\":\"spawnStep\",\"kind\":\"Spawn\",\"kernelId\":\"spawn\",\"resourceId\":null}";
        const string UpdateStep = "{\"id\":\"updateStep\",\"kind\":\"Update\",\"kernelId\":\"update\",\"resourceId\":null}";

        // The delivery JSON with one exact piece replaced.
        static string Mutated(string deliveryJson, string from, string to)
        {
            Require(deliveryJson.Contains(from), "The delivery fixture has no " + from);
            return deliveryJson.Replace(from, to);
        }

        // Core reads the delivery (libera_gpu_payload_read_program) and rejects it.
        static void RequireDeliveryRejection(string json, string message, string reason = "")
        {
            try
            {
                LiberaGpuProgram.Parse(json);
            }
            catch (ArgumentException exception)
            {
                Require(exception.Message.Contains(reason), message + " for another reason: " + exception.Message);
                return;
            }
            throw new Exception(message);
        }

        public static void Run()
        {
            string output = Output("verificationresult.txt");
            GameObject emitter = null, cameraObject = null;
            Material material = null;
            RenderTexture rt = null;
            Texture2D image = null;
            try
            {
                Require(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11, "D3D11 graphics required: " + SystemInfo.graphicsDeviceType);
                var orangeDelivery = File.ReadAllText(Fixture("Emitter.delivery.json"));
                var program = LiberaGpuProgram.Parse(orangeDelivery);
                var blue = LiberaGpuProgram.Parse(File.ReadAllText(Fixture("BlueEmitter.delivery.json")));
                Require(program.HasRenderGraph && blue.HasRenderGraph, "Deliveries must carry the sprite Render Graph");
                var shader = Shader.Find("Libera/Sprite");
                Require(shader != null && !ShaderUtil.ShaderHasError(shader), "Sprite shader import error");
                Require(program.Metadata.resources.Length == 0,
                    "A v6 sprite program declares no texture: its textures come through its material");
                RequireDeliveryRejection(Mutated(orangeDelivery, SpawnStep + "," + UpdateStep, UpdateStep + "," + SpawnStep),
                    "Update followed by Spawn was accepted");
                RequireDeliveryRejection(Mutated(orangeDelivery, UpdateStep, UpdateStep.Replace("\"Update\"", "\"Spawn\"").Replace("\"update\"", "\"spawn\"")),
                    "Two Spawn dispatches were accepted");
                // #294: the deliveries above match this engine's instruction table; another table names the node pack.
                RequireDeliveryRejection(System.Text.RegularExpressions.Regex.Replace(orangeDelivery,
                    "\"table\":\\s*\"[0-9a-f]{8}\"", "\"table\":\"00000000\""), "Another instruction table was accepted",
                    "'libera.nodes.gpu' does not match this engine's shaders");
                material = new Material(shader) { enableInstancing = true };
                emitter = new GameObject("GPU verification emitter");
                var runtime = emitter.AddComponent<LiberaGpuParticleRuntime>();
                var bindings = Array.Empty<LiberaGpuTextureBinding>();
                runtime.Configure(program, material, bindings);
                Require(!runtime.RuntimeExecuted && runtime.Capacity == 128, "Source export is not runtime execution");
                var data = new LiberaGpuParticle[128];
                runtime.Step(.1f, 0, 64, Vector3.zero);
                runtime.ReadbackForDiagnostics(data);
                Require(data[0].Alive && data[0].Age == 0, "The first Update of a new particle has a step of 0 (#562)");
                runtime.Step(.1f, 0, 0, Vector3.zero);
                runtime.ReadbackForDiagnostics(data);
                for (int i = 0; i < 128; i++)
                {
                    if (i < 64)
                    {
                        Require(data[i].Alive, "Spawn alive " + i);
                        Near(data[i].Position.y, .2019f, "Position");
                        Near(data[i].Age, .1f, "Age");
                        Near(data[i].Velocity.y, 2.019f, "Gravity");
                        Near(data[i].Lifetime, 2, "Lifetime");
                        Near(data[i].Color.w, .95f, "Fade");
                    }
                    else
                    {
                        Require(!data[i].Alive, "Spawn range");
                    }
                }
                runtime.Step(2, 0, 0, Vector3.zero);
                runtime.ReadbackForDiagnostics(data);
                Require(!data[0].Alive, "Lifetime kill");
                runtime.Step(0, 64, 64, Vector3.zero);
                runtime.ReadbackForDiagnostics(data);
                Require(data[64].Alive && !data[63].Alive, "Spawn start");
                Near(data[64].Age, 0, "Spawn age reset");
                runtime.ResetSimulation();
                runtime.StepCircular(0, 120, 16, Vector3.zero);
                runtime.ReadbackForDiagnostics(data);
                for (int i = 0; i < 128; i++)
                    Require(data[i].Alive == (i < 8 || i >= 120), "Circular spawn " + i);
                uint firstSeed = data[0].Seed;
                runtime.ResetSimulation();
                runtime.StepCircular(0, 120, 16, Vector3.zero);
                runtime.ReadbackForDiagnostics(data);
                Require(data[0].Seed == firstSeed, "Reset determinism");
                data[0].Position = new Vector3(float.NaN, 0, 0);
                data[1].Lifetime = float.PositiveInfinity;
                var testOwner = typeof(LiberaGpuParticleRuntime)
                    .GetField("resources", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).GetValue(runtime);
                var testBuffer = (ComputeBuffer)testOwner.GetType()
                    .GetField("particles", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).GetValue(testOwner);
                // #278: the buffer belongs to the pool; another effect may have the first slot.
                int testBase = (int)testOwner.GetType()
                    .GetProperty("ParticleBase", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).GetValue(testOwner);
                testBuffer.SetData(data, 0, testBase, data.Length);
                runtime.Step(0, 0, 0, Vector3.zero);
                runtime.ReadbackForDiagnostics(data);
                Require(!data[0].Alive && !data[1].Alive, "Nonfinite particles must be killed");
                bool rejected = false;
                try { runtime.Step(0, 127, 2, Vector3.zero); } catch (ArgumentOutOfRangeException) { rejected = true; }
                Require(rejected, "Invalid spawn bounds accepted");
                runtime.Step(0, 128, 0, Vector3.zero);
                for (int i = 0; i < 20; i++) runtime.Step(0, 0, 0, Vector3.zero);
                int allocated = LiberaManagedAllocations.Count(() =>
                {
                    for (int i = 0; i < 1000; i++) runtime.Step(0, 0, 0, Vector3.zero);
                });
                Require(allocated == 0, "Steady-state CPU allocations in 1000 steps: " + allocated);
                Require(runtime.DispatchCount >= 2000 && runtime.RuntimeExecuted, "Flow dispatch status");
                cameraObject = new GameObject("GPU verification camera");
                var camera = cameraObject.AddComponent<Camera>();
                camera.enabled = false; camera.clearFlags = CameraClearFlags.SolidColor; camera.backgroundColor = Color.black;
                camera.orthographic = true; camera.orthographicSize = 1; camera.transform.position = new Vector3(0, 0, -5);
                emitter.layer = 8; camera.cullingMask = 1 << 8;
                rt = new RenderTexture(128, 128, 24, RenderTextureFormat.ARGB32);
                camera.targetTexture = rt;
                image = new Texture2D(128, 128, TextureFormat.RGBA32, false);
                runtime.ResetSimulation();
                runtime.Step(0, 0, 64, Vector3.zero, camera);
                camera.Render();
                RenderTexture.active = rt; image.ReadPixels(new Rect(0, 0, 128, 128), 0, 0); image.Apply();
                LiberaTestCapture.Save(image, "image");
                var orange = image.GetPixel(64, 64);
                File.WriteAllBytes(Output("orange.png"), image.EncodeToPNG());
                Require(orange.r > .4f && orange.g > .2f && orange.b < orange.r, "Orange GPU framebuffer " + orange);
                // The Render Graph outputs (effect world): finite positions, the camera's right/up axes.
                var outputs = runtime.ReadRenderOutputsForDiagnostics(camera);
                Require(outputs.Length > 0 && Array.TrueForAll(outputs, value => !float.IsNaN(value)), "Render Graph outputs must be finite");
                var boundsField = typeof(LiberaGpuParticleRuntime).GetField("boundsSize",
                    System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic);
                Require(boundsField != null, "GPU draw bounds fixture field is available");
                boundsField.SetValue(runtime, new Vector3(.2f, .2f, .2f));
                // A connected Matrix places effect world in Unity world: the Render Graph's effect-world
                // positions move with it, and so do the draw bounds (around the effect origin).
                runtime.SetDrawTransform(Matrix4x4.Translate(new Vector3(.5f, 0, 0)), true);
                runtime.ResetSimulation();
                runtime.Step(0, 0, 64, Vector3.zero, camera);
                runtime.ReadbackForDiagnostics(data);
                Near(data[0].Position.x, 0, "Draw Matrix must not rewrite simulated position");
                camera.Render();
                RenderTexture.active = rt; image.ReadPixels(new Rect(0, 0, 128, 128), 0, 0); image.Apply();
                LiberaTestCapture.Save(image, "image");
                var matrixPixel = image.GetPixel(96, 64);
                File.WriteAllBytes(Output("draw-matrix.png"), image.EncodeToPNG());
                Require(matrixPixel.r > .4f && matrixPixel.g > .2f && matrixPixel.b < matrixPixel.r,
                    "Connected Matrix moves effect world and its draw bounds " + matrixPixel);
                runtime.SetDrawTransform(Matrix4x4.identity, false);
                runtime.ResetSimulation();
                runtime.Step(0, 0, 64, new Vector3(10, 0, 0), camera);
                camera.Render();
                RenderTexture.active = rt; image.ReadPixels(new Rect(0, 0, 128, 128), 0, 0); image.Apply();
                LiberaTestCapture.Save(image, "image");
                var legacyPlacementPixel = image.GetPixel(64, 64);
                Require(legacyPlacementPixel.r < .1f && legacyPlacementPixel.g < .1f && legacyPlacementPixel.b < .1f,
                    "Disconnected Matrix preserves legacy world-space emitter placement " + legacyPlacementPixel);
                string hash = runtime.SourceContentHash;
                runtime.Configure(blue, material, bindings);
                Require(hash != runtime.SourceContentHash && !runtime.RuntimeExecuted, "Hot reload metadata");
                emitter.layer = 9; camera.cullingMask = 1 << 9;
                runtime.Step(0, 0, 64, Vector3.zero, camera);
                camera.Render();
                RenderTexture.active = rt; image.ReadPixels(new Rect(0, 0, 128, 128), 0, 0); image.Apply();
                LiberaTestCapture.Save(image, "image");
                var bluePixel = image.GetPixel(64, 64);
                File.WriteAllBytes(Output("blue.png"), image.EncodeToPNG());
                Require(bluePixel.b > .4f && bluePixel.r < .1f, "Blue GPU framebuffer " + bluePixel);
                RequireDeliveryRejection(Mutated(orangeDelivery, "\"version\":1,", "\"version\":99,"), "Unsupported metadata version accepted");
                RequireDeliveryRejection(Mutated(orangeDelivery, "\"kind\":\"RenderSprite\"", "\"kind\":\"ComputePass\""),
                    "Unsupported flow accepted");
                RequireDeliveryRejection(Mutated(orangeDelivery, "\"particleStride\":80", "\"particleStride\":64"),
                    "Invalid particle stride accepted");
                rejected = false;
                try { runtime.Configure(program, material, new[] { new LiberaGpuTextureBinding { resourceId = "undeclared", texture = Texture2D.whiteTexture } }); }
                catch (ArgumentException) { rejected = true; }
                Require(rejected && runtime.IsConfigured && runtime.SourceContentHash != hash, "Invalid rebind must preserve previous runtime");
                rejected = false;
                try { LiberaGpuProgram.Parse(orangeDelivery.Replace("sampleEmitter", "otherEmitter")); } catch (ArgumentException) { rejected = true; }
                Require(rejected && runtime.IsConfigured, "Canonical IR that does not match its content hash must be rejected");
                runtime.Dispose(); runtime.Dispose();
                Require(!runtime.IsConfigured, "Dispose");
                Require(LiberaGpuParticleRuntime.PendingRetirements > 0, "Submitted buffers must await retirement");
                File.WriteAllText(output, "PASS\nUnity: " + Application.unityVersion + "\nDevice: " + SystemInfo.graphicsDeviceName + "\nAPI: " + SystemInfo.graphicsDeviceType + "\nPipeline: " + (GraphicsSettings.currentRenderPipeline == null ? "Built-in" : GraphicsSettings.currentRenderPipeline.GetType().FullName) + "\n1000 steps managed bytes: " + allocated + "\nOrange: " + orange + "\nBlue: " + bluePixel + "\nAsync compute: " + SystemInfo.supportsAsyncCompute + "\n");
                LiberaVerification.End(0);
            }
            catch (Exception e)
            {
                File.WriteAllText(output, "FAIL\n" + e);
                Debug.LogException(e);
                LiberaVerification.End(1);
            }
            finally
            {
                RenderTexture.active = null;
                if (emitter != null) UnityEngine.Object.DestroyImmediate(emitter);
                if (cameraObject != null) UnityEngine.Object.DestroyImmediate(cameraObject);
                if (material != null) UnityEngine.Object.DestroyImmediate(material);
                if (image != null) UnityEngine.Object.DestroyImmediate(image);
                if (rt != null) { rt.Release(); UnityEngine.Object.DestroyImmediate(rt); }
            }
        }
    }
}
