using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    [InitializeOnLoad]
    public static class LiberaGpuPlayModeVerification
    {
        const string SessionKey = "LiberaGpuPlayModeVerification.Active";
        static GameObject emitter, cameraObject;
        static LiberaGpuParticleRuntime runtime;
        static LiberaGpuProgram orangeProgram, blueProgram;
        static Material material;
        static RenderTexture target;
        static Texture2D image;
        static LiberaGpuTextureBinding[] bindings;
        static int phase, afterFrame, steppedFrame;
        static double deadline;
        static string Output(string file)
        {
            string directory = Environment.GetEnvironmentVariable("LIBERA_GPU_VERIFICATION_DIR");
            return string.IsNullOrEmpty(directory) ? Path.GetFullPath(file) : Path.Combine(directory, file);
        }
        static LiberaGpuPlayModeVerification()
        {
            EditorApplication.playModeStateChanged += OnPlayModeChanged;
        }

        public static void Run()
        {
            File.WriteAllText(Output("playmode-verification.txt"), "STARTED\n");
            SessionState.SetBool(SessionKey, true);
            EditorApplication.isPlaying = true;
        }

        static void OnPlayModeChanged(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(SessionKey, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Require(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11, "The verification requires D3D11");
                VerifyScopeLifetime();
                orangeProgram = LiberaGpuVerification.Program(LiberaGpuVerification.Block("Emitter"));
                blueProgram = LiberaGpuVerification.Program(LiberaGpuVerification.Block("BlueEmitter"));
                var shader = Shader.Find("Libera/Sprite");
                Require(shader != null && shader.isSupported, "Missing sprite shader");
                material = new Material(shader) { enableInstancing = true };
                bindings = Array.Empty<LiberaGpuTextureBinding>();
                cameraObject = new GameObject("GPU PlayMode camera");
                var camera = cameraObject.AddComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.orthographic = true;
                camera.orthographicSize = 2;
                camera.cullingMask = 1 << 8;
                camera.transform.position = new Vector3(0, 0, -5);
                target = new RenderTexture(128, 128, 24, RenderTextureFormat.ARGB32);
                camera.targetTexture = target;
                image = new Texture2D(128, 128, TextureFormat.RGBA32, false);
                Time.captureDeltaTime = 1f / 60f;
                NewEmitter(blueProgram);
                deadline = EditorApplication.timeSinceStartup + 60;
                phase = 0;
                afterFrame = Time.frameCount + 8;
                EditorApplication.update += Tick;
            }
            catch (Exception e) { Fail(e); }
        }

        // Who may still read the particles of an emitter, on the CPU side: null buffers are never bound.
        static void VerifyScopeLifetime()
        {
            const System.Reflection.BindingFlags flags = System.Reflection.BindingFlags.Instance |
                System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Public;
            var ownerType = typeof(LiberaGpuParticleRuntime).Assembly.GetType("LiberaFx.Unity.LiberaGpuParticleResources", true);
            var constructor = System.Linq.Enumerable.Single(ownerType.GetConstructors(flags));
            object New() => constructor.Invoke(new object[constructor.GetParameters().Length]);
            object Call(object owner, string method) => ownerType.GetMethod(method, flags).Invoke(owner, null);
            bool Current(object lease) => (bool)lease.GetType().GetProperty("IsCurrent", flags).GetValue(lease);
            bool Refused(object owner)
            {
                try { ((IDisposable)Call(owner, "AcquireConsumer")).Dispose(); return false; }
                catch (System.Reflection.TargetInvocationException) { return true; }
            }
            object changed = New(), closed = New(), retired = New();
            using (var before = (IDisposable)Call(changed, "AcquireConsumer"))
            {
                Require(Current(before), "A new reader must be current");
                Call(changed, "BeginMutation");
                Require(!Current(before) && !Refused(changed), "A step revokes the readers from before it, not the next ones");
            }
            Call(closed, "CloseScope");
            Call(closed, "InvalidateScope");
            Require(Refused(closed), "A closed scope must stay closed");
            using (var reader = (IDisposable)Call(retired, "AcquireConsumer"))
            {
                Call(retired, "Retire");
                Require(!Current(reader) && Refused(retired), "Retired particles take no reader");
            }
            Call(changed, "Retire");
            Call(closed, "Retire");
        }

        static void NewEmitter(LiberaGpuProgram program)
        {
            emitter = new GameObject("GPU PlayMode emitter");
            emitter.layer = 8;
            runtime = emitter.AddComponent<LiberaGpuParticleRuntime>();
            Configure(program);
            Require(!runtime.RuntimeExecuted, "Source export is not runtime execution");
            runtime.StartSimulation();
        }

        static void Configure(LiberaGpuProgram program) => runtime.ConfigureForSpawnable(program, material, bindings, 1, 1000);

        static void Tick()
        {
            try
            {
                Require(EditorApplication.timeSinceStartup < deadline, "PlayMode verification timed out in phase " + phase);
                // The effect steps its particles once in a frame.
                if (runtime && runtime.IsRunning && Time.frameCount != steppedFrame)
                {
                    steppedFrame = Time.frameCount;
                    runtime.StepSpawnable(Time.deltaTime, Vector3.zero);
                }
                if (Time.frameCount < afterFrame) return;
                switch (phase)
                {
                    case 0:
                        Require(runtime.IsRunning && runtime.RuntimeExecuted && runtime.DispatchCount > 0 && runtime.DrawCount > 0, "The steps did not execute");
                        var particles = new LiberaGpuParticle[runtime.Capacity];
                        runtime.ReadbackForDiagnostics(particles);
                        bool updated = false;
                        foreach (var particle in particles)
                            if (particle.Alive && particle.Age > 0 && particle.Position.y > 0 &&
                                particle.Velocity.y < 3f) { updated = true; break; }
                        Require(updated, "GPU spawn/update did not advance particles");
                        var previousOwner = typeof(LiberaGpuParticleRuntime).GetField("resources",
                            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).GetValue(runtime);
                        var previousDraw = previousOwner.GetType().GetProperty("Draw",
                            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).GetValue(previousOwner);
                        var previousArgs = (ComputeBuffer)previousDraw.GetType().GetField("args",
                            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).GetValue(previousDraw);
                        typeof(LiberaGpuParticleRuntime).GetMethod("ConfigureSpriteAnimation",
                            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).Invoke(runtime, new object[] { null });
                        var replacementDraw = previousOwner.GetType().GetProperty("Draw",
                            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).GetValue(previousOwner);
                        Require(!ReferenceEquals(previousDraw, replacementDraw) && previousArgs.IsValid(),
                            "Presentation replacement must retain the old queued draw bundle");
                        Capture(true, "playmode-blue.png");
                        string oldHash = runtime.SourceContentHash;
                        Configure(orangeProgram);
                        var replacementOwner = typeof(LiberaGpuParticleRuntime).GetField("resources",
                            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).GetValue(runtime);
                        Require(!ReferenceEquals(previousOwner, replacementOwner),
                            "Reconfigure must replace the entire particle resource owner");
                        Require(!runtime.RuntimeExecuted && runtime.SourceContentHash != oldHash && LiberaGpuParticleRuntime.PendingRetirements > 0,
                            "Reconfigure did not retire previous GPU buffers");
                        runtime.StartSimulation();
                        phase = 1; afterFrame = Time.frameCount + 8;
                        break;
                    case 1:
                        Require(runtime.RuntimeExecuted && LiberaGpuParticleRuntime.PendingRetirements == 0, "Reconfigured buffers did not retire");
                        Capture(false, "playmode-orange.png");
                        runtime.enabled = false;
                        Require(!runtime.IsConfigured && !runtime.IsRunning && LiberaGpuParticleRuntime.PendingRetirements > 0, "OnDisable did not retire buffers");
                        phase = 2; afterFrame = Time.frameCount + 5;
                        break;
                    case 2:
                        Require(LiberaGpuParticleRuntime.PendingRetirements == 0, "Disabled component retirement did not complete");
                        runtime.enabled = true;
                        Require(!runtime.IsConfigured && !runtime.IsRunning, "Only the effect configures its particles again");
                        Configure(orangeProgram);
                        runtime.StartSimulation();
                        Require(runtime.IsConfigured && runtime.IsRunning && !runtime.RuntimeExecuted, "A component that was disabled did not start again");
                        phase = 3; afterFrame = Time.frameCount + 6;
                        break;
                    case 3:
                        Require(runtime.RuntimeExecuted, "Reenabled component did not step");
                        UnityEngine.Object.Destroy(emitter);
                        phase = 4; afterFrame = Time.frameCount + 5;
                        break;
                    case 4:
                        Require(emitter == null && LiberaGpuParticleRuntime.PendingRetirements == 0, "Destroyed component retirement did not complete");
                        NewEmitter(blueProgram);
                        phase = 5; afterFrame = Time.frameCount + 6;
                        break;
                    case 5:
                        Require(runtime.RuntimeExecuted, "Replacement component did not step");
                        runtime.Dispose();
                        Require(!runtime.IsConfigured && !runtime.IsRunning && LiberaGpuParticleRuntime.PendingRetirements > 0, "Dispose did not retire GPU buffers");
                        runtime.Dispose();
                        UnityEngine.Object.Destroy(emitter);
                        phase = 6; afterFrame = Time.frameCount + 5;
                        break;
                    case 6:
                        Require(emitter == null && LiberaGpuParticleRuntime.PendingRetirements == 0, "Replacement retirement did not complete");
                        Finish();
                        break;
                }

            }
            catch (Exception e) { Fail(e); }
        }

        static void Capture(bool blue, string file)
        {
            RenderTexture.active = target;
            image.ReadPixels(new Rect(0, 0, 128, 128), 0, 0);
            image.Apply();
            LiberaTestCapture.Save(image, "image");
            RenderTexture.active = null;
            bool found = false;
            foreach (var pixel in image.GetPixels32())
                if (blue ? pixel.b > 100 && pixel.r < 50 : pixel.r > 100 && pixel.g > 50 && pixel.b < pixel.r)
                { found = true; break; }
            Require(found, "Automatic camera did not render " + file);
            File.WriteAllBytes(Output(file), image.EncodeToPNG());
        }

        static void Require(bool value, string message) { if (!value) throw new Exception(message); }

        static void Finish()
        {
            File.WriteAllText(Output("playmode-verification.txt"), "PASS\nUnity: " + Application.unityVersion + "\nDevice: " + SystemInfo.graphicsDeviceName +
                "\nAPI: " + SystemInfo.graphicsDeviceType + "\nPipeline: " +
                (GraphicsSettings.currentRenderPipeline == null ? "Built-in" : GraphicsSettings.currentRenderPipeline.GetType().FullName) +
                "\nGPU spawn/update, camera framebuffer, reconfigure, disable, reenable, disposal and destroy: passed\nPending retirements: " +
                LiberaGpuParticleRuntime.PendingRetirements + "\nAsync compute: " + SystemInfo.supportsAsyncCompute + "\n");
            Cleanup();
            EditorApplication.Exit(0);
        }

        static void Fail(Exception e)
        {
            File.WriteAllText(Output("playmode-verification.txt"), "FAIL\n" + e);
            Debug.LogException(e);
            Cleanup();
            EditorApplication.Exit(1);
        }

        static void Cleanup()
        {
            EditorApplication.update -= Tick;
            SessionState.EraseBool(SessionKey);
            Time.captureDeltaTime = 0;
            if (runtime != null) runtime.Dispose();
            if (emitter != null) UnityEngine.Object.Destroy(emitter);
            if (cameraObject != null) UnityEngine.Object.Destroy(cameraObject);
            if (target != null) { target.Release(); UnityEngine.Object.Destroy(target); }
            if (image != null) UnityEngine.Object.Destroy(image);
            if (material != null) UnityEngine.Object.Destroy(material);
        }
    }
}
