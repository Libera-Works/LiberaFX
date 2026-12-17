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
        static int phase, afterFrame;
        static double deadline;
        static bool SelectedVerification =>
            Environment.GetEnvironmentVariable("LIBERA_GPU_SELECTED_VERIFICATION") == "1";
        const System.Reflection.BindingFlags PrivateInstance = System.Reflection.BindingFlags.Instance |
            System.Reflection.BindingFlags.NonPublic;
        static object selectedProposal, selectedSibling, selectedBefore;
        static IDisposable selectedLease, secondSelectedLease;
        static ComputeBuffer heldSelectedBuffer;
        static object selectedEventCursor;

        static object PrivateCall(string method, params object[] arguments) =>
            typeof(LiberaGpuParticleRuntime).GetMethod(method, PrivateInstance).Invoke(runtime, arguments);
        static object PrivateField(string name) =>
            typeof(LiberaGpuParticleRuntime).GetField(name, PrivateInstance).GetValue(runtime);
        static bool SelectedCurrent(IDisposable lease) =>
            (bool)lease.GetType().GetProperty("IsCurrent", PrivateInstance).GetValue(lease);
        static int CommitSelected() => (int)PrivateCall("TryCommitSelectedFrame", selectedProposal);
        static object SelectedHost(object selected) =>
            selected.GetType().GetField("host", PrivateInstance).GetValue(selected);
        static T HostState<T>(object selected, string field)
        {
            var host = SelectedHost(selected);
            var state = host.GetType().GetField("snapshot", PrivateInstance).GetValue(host);
            return (T)state.GetType().GetField(field, PrivateInstance).GetValue(state);
        }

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
                Require(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11 ||
                    SelectedVerification && SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D12,
                    "Legacy verification requires D3D11; private selected verification also admits D3D12");
                VerifyScopeLifetime();
                orangeProgram = LiberaGpuProgram.Parse(File.ReadAllText(Fixture("Emitter.delivery.json")));
                blueProgram = LiberaGpuProgram.Parse(File.ReadAllText(Fixture("BlueEmitter.delivery.json")));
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

        // CPU admission only: null buffers are never bound/submitted. These
        // leases do not fabricate GPU Ready receipts or completion evidence.
        static void VerifyScopeLifetime()
        {
            const System.Reflection.BindingFlags flags = System.Reflection.BindingFlags.Instance |
                System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Public;
            var ownerType = typeof(LiberaGpuParticleRuntime).Assembly.GetType("LiberaFx.Unity.LiberaGpuParticleResources", true);
            // The one constructor that takes a scope epoch; every other argument (buffers, mesh, pool slot) is
            // left null, so an added optional parameter does not break this lookup.
            var ownerConstructor = System.Linq.Enumerable.Single(ownerType.GetConstructors(flags),
                c => Array.Exists(c.GetParameters(), p => p.Name == "scopeEpoch"));
            var scopeIndex = Array.FindIndex(ownerConstructor.GetParameters(), p => p.Name == "scopeEpoch");
            object NewOwner(object scope)
            {
                var arguments = new object[ownerConstructor.GetParameters().Length];
                arguments[scopeIndex] = scope;
                return ownerConstructor.Invoke(arguments);
            }
            var root = NewOwner(null);
            var scope = ownerType.GetField("scopeEpoch", flags).GetValue(root);
            object Descendant()
            {
                var owner = NewOwner(scope);
                ownerType.GetField("sourceTicket", flags).SetValue(owner,
                    scope.GetType().GetMethod("Capture", flags).Invoke(scope, null));
                ownerType.GetField("hasSource", flags).SetValue(owner, true);
                ownerType.GetMethod("SealRecorded", flags).Invoke(owner, null);
                return owner;
            }
            var child = Descendant();
            var descendant = Descendant();
            var rootLease = (IDisposable)ownerType.GetMethod("AcquireConsumer", flags).Invoke(root, new object[] {false});
            var childLease = (IDisposable)ownerType.GetMethod("AcquireConsumer", flags).Invoke(child, new object[] {true});
            var lease = (IDisposable)ownerType.GetMethod("AcquireConsumer", flags).Invoke(descendant, new object[] {true});
            bool Current(IDisposable value) => (bool)value.GetType().GetProperty("IsCurrent", flags).GetValue(value);
            try
            {
                ownerType.GetMethod("Retire", flags).Invoke(root, null);
                Require(!Current(rootLease) && Current(childLease) && Current(lease),
                    "Root physical retirement revoked the inherited logical scope");
                rootLease.Dispose();
                ownerType.GetMethod("Retire", flags).Invoke(child, null);
                childLease.Dispose();
                Require(Current(lease), "Intermediate physical retirement revoked the descendant");
                var foreignScope = Activator.CreateInstance(scope.GetType(), true);
                var sourceField = ownerType.GetField("sourceTicket", flags);
                var originalTicket = sourceField.GetValue(descendant);
                sourceField.SetValue(descendant, foreignScope.GetType().GetMethod("Capture", flags).Invoke(foreignScope, null));
                Require(!Current(lease), "An equal revision from another scope was accepted as the source");
                sourceField.SetValue(descendant, originalTicket);
                Require(Current(lease), "Restoring the original source scope did not restore CPU admission");
                bool refused = false;
                try { ownerType.GetMethod("AcquireLegacyConsumer", flags).Invoke(descendant, null); }
                catch (System.Reflection.TargetInvocationException exception)
                {
                    refused = exception.InnerException is InvalidOperationException;
                }
                Require(refused, "A private generation escaped into legacy draw/readback acquisition");
                scope.GetType().GetMethod("Invalidate", flags).Invoke(scope, null);
                Require(!Current(lease), "Scope cancellation did not revoke the old descendant lease");
                scope.GetType().GetMethod("Close", flags).Invoke(scope, null);
                scope.GetType().GetMethod("Invalidate", flags).Invoke(scope, null);
                var terminal = scope.GetType().GetMethod("Capture", flags).Invoke(scope, null);
                Require(!(bool)terminal.GetType().GetProperty("IsCurrent", flags).GetValue(terminal),
                    "A terminally closed scope reopened on mutation");
            }
            finally
            {
                rootLease.Dispose(); childLease.Dispose(); lease.Dispose();
                foreach (var owner in new[] {root, child, descendant})
                    ownerType.GetMethod("Retire", flags).Invoke(owner, null);
            }
        }

        static void NewEmitter(LiberaGpuProgram program)
        {
            emitter = new GameObject("GPU PlayMode emitter");
            emitter.layer = 8;
            runtime = emitter.AddComponent<LiberaGpuParticleRuntime>();
            typeof(LiberaGpuParticleRuntime).GetField("spawnRate", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(runtime, 1000f);
            runtime.Configure(program, material, bindings);
            Require(!runtime.RuntimeExecuted, "Source export is not runtime execution");
            VerifyInactiveBirth();
            runtime.StartSimulation();
        }

        static void Tick()
        {
            try
            {
                Require(EditorApplication.timeSinceStartup < deadline, "PlayMode verification timed out in phase " + phase);
                if (Time.frameCount < afterFrame) return;
                switch (phase)
                {
                    case 0:
                        Require(runtime.IsRunning && runtime.RuntimeExecuted && runtime.DispatchCount > 0 && runtime.DrawCount > 0, "Component Update did not execute");
                        var particles = new LiberaGpuParticle[runtime.Capacity];
                        runtime.ReadbackForDiagnostics(particles);
                        bool updated = false;
                        foreach (var particle in particles)
                            if (particle.alive != 0 && particle.positionAge.w > 0 && particle.positionAge.y > 0 &&
                                particle.velocityLifetime.y < 3f) { updated = true; break; }
                        Require(updated, "Automatic GPU spawn/update did not advance particles");
                        VerifyInactiveRecording();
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
                        runtime.Configure(orangeProgram, material, bindings);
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
                        Require(runtime.IsConfigured && runtime.IsRunning && !runtime.RuntimeExecuted, "OnEnable did not restart configured program");
                        phase = 3; afterFrame = Time.frameCount + 6;
                        break;
                    case 3:
                        Require(runtime.RuntimeExecuted, "Reenabled component did not update");
                        UnityEngine.Object.Destroy(emitter);
                        phase = 4; afterFrame = Time.frameCount + 5;
                        break;
                    case 4:
                        Require(emitter == null && LiberaGpuParticleRuntime.PendingRetirements == 0, "Destroyed component retirement did not complete");
                        NewEmitter(blueProgram);
                        phase = 5; afterFrame = Time.frameCount + 6;
                        break;
                    case 5:
                        Require(runtime.RuntimeExecuted, "Replacement component did not update");
                        runtime.Dispose();
                        Require(!runtime.IsConfigured && !runtime.IsRunning && LiberaGpuParticleRuntime.PendingRetirements > 0, "Dispose did not retire GPU buffers");
                        runtime.Dispose();
                        UnityEngine.Object.Destroy(emitter);
                        phase = 6; afterFrame = Time.frameCount + 5;
                        break;
                    case 6:
                        Require(emitter == null && LiberaGpuParticleRuntime.PendingRetirements == 0, "Replacement retirement did not complete");
                        if (!SelectedVerification)
                        {
                            Finish();
                            break;
                        }
                        Require(SystemInfo.supportsAsyncGPUReadback && SystemInfo.supportsGraphicsFence &&
                            SystemInfo.supportsAsyncCompute, "Selected verification needs real async readback and fences");
                        emitter = new GameObject("GPU selected-frame verification") {layer = 8};
                        runtime = emitter.AddComponent<LiberaGpuParticleRuntime>();
                        runtime.Configure(blueProgram, null, bindings); // the built-in default sprite
                        PrivateCall("BeginSelectedVerification");
                        selectedBefore = PrivateField("selectedFrame");
                        Require(HostState<ulong>(selectedBefore, "generation") != 0 &&
                            HostState<ulong>(selectedBefore, "revision") == 1 &&
                            HostState<double>(selectedBefore, "effectTime") == 0,
                            "Private baseline does not own its real independently created root Host");
                        PrivateCall("QueueSelectedBurst", 1u);
                        selectedProposal = PrivateCall("StageSelectedFrame", 1f / 128, 0f);
                        ((IDisposable)selectedProposal).Dispose(); // Abort real recorded work.
                        Require(ReferenceEquals(selectedBefore, PrivateField("selectedFrame")) &&
                            (uint)PrivateField("frame") == 0 && (uint)PrivateField("privateQueuedBurst") == 1,
                            "Abort changed selected CPU state or consumed its burst");
                        selectedProposal = PrivateCall("StageSelectedFrame", 1f / 128, 0f);
                        selectedSibling = PrivateCall("StageSelectedFrame", 1f / 128, 0f);
                        phase = 7; afterFrame = Time.frameCount + 1;
                        break;
                    case 7:
                        int firstCommit = CommitSelected();
                        if (firstCommit == 0)
                        {
                            Require((uint)PrivateField("frame") == 0 && (uint)PrivateField("privateQueuedBurst") == 1,
                                "Pending GPU completion advanced CPU state");
                            break;
                        }
                        Require(firstCommit == 1 && (uint)PrivateField("frame") == 1 &&
                            (uint)PrivateField("cursor") == 1 && (uint)PrivateField("privateQueuedBurst") == 0 &&
                            (float)PrivateField("elapsed") == 1f / 128 && runtime.RuntimeExecuted,
                            "GPU receipt/fence did not commit the complete CPU frame");
                        var selectedHostFrame = PrivateField("selectedFrame");
                        Require(HostState<ulong>(selectedHostFrame, "generation") ==
                                HostState<ulong>(selectedBefore, "generation") &&
                            HostState<ulong>(selectedHostFrame, "revision") == 2 &&
                            HostState<double>(selectedHostFrame, "effectTime") == 1.0 / 128 &&
                            HostState<double>(selectedBefore, "effectTime") == 0 &&
                            HostState<uint>(selectedHostFrame, "pendingEvents") == 0,
                            "Selected GPU payload and actual Host VM/clock revision diverged");
                        var rootHost = SelectedHost(selectedHostFrame);
                        var emptyClaim = new object[] {null, null};
                        Require((NativeResult)rootHost.GetType().GetMethod("Claim", PrivateInstance).Invoke(rootHost, emptyClaim) ==
                            NativeResult.NotReady, "Empty root batch fabricated an event");
                        Require((int)PrivateCall("TryCommitSelectedFrame", selectedSibling) == 2,
                            "A sibling committed against an obsolete source reference");
                        selectedProposal = selectedSibling = null;
                        selectedLease = (IDisposable)PrivateCall("AcquireSelectedFrame");
                        secondSelectedLease = (IDisposable)PrivateCall("AcquireSelectedFrame");
                        selectedBefore = PrivateField("selectedFrame");
                        var selectedOwner = PrivateField("resources");
                        Require(ReferenceEquals(SelectedHost(selectedBefore),
                                selectedOwner.GetType().GetField("verificationHost", PrivateInstance).GetValue(selectedOwner)),
                            "Physical GPU owner does not retain its selected Host through retirement");
                        heldSelectedBuffer = (ComputeBuffer)selectedOwner.GetType().GetField("particles", PrivateInstance).GetValue(selectedOwner);
                        Require(SelectedCurrent(selectedLease) && SelectedCurrent(secondSelectedLease),
                            "Concurrent consumers did not acquire the committed frame");
                        phase = 8; afterFrame = Time.frameCount + 5;
                        break;
                    case 8:
                        Capture(true, "playmode-selected-blue.png"); // Actual runtime camera callback.
                        var selectedParticles = new LiberaGpuParticle[runtime.Capacity];
                        runtime.ReadbackForDiagnostics(selectedParticles); // Actual public readback branch.
                        Require(selectedParticles[0].alive == 1 && selectedParticles[0].positionAge.w > 0 &&
                            runtime.DrawCount > 0, "Selected draw/readback did not use the committed payload");
                        selectedProposal = PrivateCall("StageSelectedFrame", 1f / 128, 0f);
                        phase = 9; afterFrame = Time.frameCount + 1;
                        break;
                    case 9:
                        var observedWords = (uint[])selectedProposal.GetType().GetField("receiptWords", PrivateInstance).GetValue(selectedProposal);
                        if (observedWords == null) break;
                        // CPU gate fault injection over a REAL readback. This is
                        // not a claim that the GPU produced status Ready|Failed.
                        observedWords[0] = 3;
                        int failedCommit = CommitSelected();
                        if (failedCommit == 0) break;
                        Require(failedCommit == 2 && ReferenceEquals(selectedBefore, PrivateField("selectedFrame")) &&
                            (uint)PrivateField("frame") == 1 && SelectedCurrent(selectedLease),
                            "A non-exact Ready receipt changed the old committed generation");
                        selectedProposal = PrivateCall("StageSelectedFrame", 1f / 128, 0f);
                        phase = 10;
                        break;
                    case 10:
                        int secondCommit = CommitSelected();
                        if (secondCommit == 0) break;
                        Require(secondCommit == 1 && (uint)PrivateField("frame") == 2 &&
                            !SelectedCurrent(selectedLease) && !SelectedCurrent(secondSelectedLease) &&
                            heldSelectedBuffer.IsValid(), "Old admission/physical retention was inconsistent");
                        selectedLease.Dispose(); selectedLease = null;
                        Require(heldSelectedBuffer.IsValid(), "First consumer released a concurrently held payload");
                        int retiring = LiberaGpuParticleRuntime.PendingRetirements;
                        secondSelectedLease.Dispose(); secondSelectedLease = null;
                        Require(heldSelectedBuffer.IsValid() && LiberaGpuParticleRuntime.PendingRetirements > retiring,
                            "Final CPU lease disposal was mistaken for GPU completion");
                        selectedBefore = PrivateField("selectedFrame");
                        selectedProposal = PrivateCall("StageSelectedFrame", 1f / 128, 0f);
                        PrivateCall("QueueSelectedBurst", 1u);
                        Require(CommitSelected() == 2 && ReferenceEquals(selectedBefore, PrivateField("selectedFrame")),
                            "Input cancellation changed the committed frame");
                        selectedLease = (IDisposable)PrivateCall("AcquireSelectedFrame");
                        selectedProposal = PrivateCall("StageSelectedFrame", 1f / 128, 0f);
                        runtime.StopSimulation();
                        Require(CommitSelected() == 2 && !SelectedCurrent(selectedLease) &&
                            (uint)PrivateField("frame") == 2, "Stop committed or failed to revoke pending work");
                        var untouched = new LiberaGpuParticle[runtime.Capacity];
                        untouched[0].alive = 99;
                        bool revokedRead = false;
                        try { runtime.ReadbackForDiagnostics(untouched); }
                        catch (InvalidOperationException) { revokedRead = true; }
                        Require(revokedRead && untouched[0].alive == 99,
                            "A revoked selected readback replaced caller-owned results");
                        runtime.ResetSimulation();
                        Require(PrivateField("selectedFrame") == null && (uint)PrivateField("frame") == 0 &&
                            !runtime.RuntimeExecuted && runtime.DispatchCount == 0,
                            "Reset did not replace the sealed payload with a fresh legacy scope");
                        selectedLease.Dispose(); selectedLease = null;
                        selectedProposal = selectedSibling = selectedBefore = null;
                        PrivateCall("BeginSelectedVerification");
                        PrivateCall("QueueSelectedBurst", 1u);
                        selectedProposal = PrivateCall("StageSelectedFrame", 1f / 128, 0f);
                        phase = 13; afterFrame = Time.frameCount + 1;
                        break;
                    case 13:
                        int beforeForceCommit = CommitSelected();
                        if (beforeForceCommit == 0) break;
                        Require(beforeForceCommit == 1, "Live selected baseline for terminal control did not commit");
                        selectedBefore = PrivateField("selectedFrame");
                        PrivateCall("QueueSelectedBurst", 1u);
                        selectedProposal = PrivateCall("StageSelectedForceFrame");
                        ((IDisposable)selectedProposal).Dispose();
                        Require(ReferenceEquals(selectedBefore, PrivateField("selectedFrame")) &&
                            HostState<uint>(selectedBefore, "pendingEvents") == 0 &&
                            (uint)PrivateField("privateQueuedBurst") == 1,
                            "Aborted real force consumed the source's events or burst");
                        selectedProposal = PrivateCall("StageSelectedForceFrame");
                        phase = 14; afterFrame = Time.frameCount + 1;
                        break;
                    case 14:
                        int terminalCommit = CommitSelected();
                        if (terminalCommit == 0) break;
                        Require(terminalCommit == 1 && HostState<uint>(PrivateField("selectedFrame"), "flags") == 1 &&
                            HostState<uint>(PrivateField("selectedFrame"), "pendingEvents") == 1 &&
                            (uint)PrivateField("privateQueuedBurst") == 0,
                            "Real Host event did not commit with the terminal GPU cohort");
                        var claim = new object[] {null, null};
                        Require((NativeResult)PrivateCall("ClaimSelectedVerificationEvent", claim) == NativeResult.Ok &&
                            (uint)claim[1].GetType().GetField("Kind").GetValue(claim[1]) == 5 &&
                            (double)claim[1].GetType().GetField("Time").GetValue(claim[1]) ==
                                HostState<double>(PrivateField("selectedFrame"), "effectTime"),
                            "Current selected adapter did not copy a real ForceTerminated event");
                        selectedEventCursor = claim[0];
                        Require((NativeResult)PrivateCall("ClaimSelectedVerificationEvent", new object[] {null, null}) ==
                            NativeResult.Busy, "In-flight real event was claimed twice");
                        var wrongCursor = Activator.CreateInstance(selectedEventCursor.GetType());
                        foreach (var field in selectedEventCursor.GetType().GetFields(PrivateInstance))
                            field.SetValue(wrongCursor, field.GetValue(selectedEventCursor));
                        wrongCursor.GetType().GetField("sequence", PrivateInstance).SetValue(wrongCursor, 2ul);
                        Require((NativeResult)PrivateCall("AcknowledgeSelectedVerificationEvent", wrongCursor) == NativeResult.NotReady &&
                            (NativeResult)PrivateCall("AcknowledgeSelectedVerificationEvent", selectedEventCursor) == NativeResult.Ok &&
                            (NativeResult)PrivateCall("AcknowledgeSelectedVerificationEvent", selectedEventCursor) == NativeResult.Ok &&
                            (NativeResult)PrivateCall("ClaimSelectedVerificationEvent", new object[] {null, null}) == NativeResult.NotReady,
                            "Real batch ACK order/duplicate/live pending handling failed");
                        var terminalParticles = new LiberaGpuParticle[runtime.Capacity];
                        terminalParticles[0].alive = 99;
                        bool terminalReadRejected = false;
                        try { runtime.ReadbackForDiagnostics(terminalParticles); }
                        catch (InvalidOperationException) { terminalReadRejected = true; }
                        int drawsBeforeTerminal = runtime.DrawCount;
                        PrivateCall("DrawSelectedFrame", new object[] {null});
                        Require(terminalReadRejected && terminalParticles[0].alive == 99 &&
                            runtime.DrawCount == drawsBeforeTerminal, "Terminal cohort fabricated data or admitted drawing");
                        runtime.ResetSimulation();
                        Require((NativeResult)PrivateCall("AcknowledgeSelectedVerificationEvent", selectedEventCursor) ==
                            NativeResult.NotReady, "Reset retained an old event cursor");
                        PrivateCall("BeginSelectedVerification");
                        selectedProposal = PrivateCall("StageSelectedForceFrame");
                        phase = 15; afterFrame = Time.frameCount + 1;
                        break;
                    case 15:
                        int stopTerminalCommit = CommitSelected();
                        if (stopTerminalCommit == 0) break;
                        Require(stopTerminalCommit == 1, "Fresh zero-time terminal frame did not run real kernels");
                        var stopClaim = new object[] {null, null};
                        Require((NativeResult)PrivateCall("ClaimSelectedVerificationEvent", stopClaim) == NativeResult.Ok,
                            "Fresh terminal event missing");
                        runtime.StopSimulation();
                        Require((NativeResult)PrivateCall("AcknowledgeSelectedVerificationEvent", stopClaim[0]) ==
                            NativeResult.NotReady, "Stop accepted an in-flight old ACK");
                        runtime.ResetSimulation();
                        selectedEventCursor = selectedProposal = selectedBefore = null;
                        PrivateCall("BeginSelectedEventVerification");
                        PrivateCall("QueueSelectedBurst", 1u);
                        selectedBefore = PrivateField("selectedFrame");
                        PrivateCall("SetSelectedVerificationInputs", new Vector3(1, 0, 0), 2d, 37u);
                        selectedProposal = PrivateCall("StageSelectedEventFrame", 1f / 128, 0f);
                        ((IDisposable)selectedProposal).Dispose();
                        Require(ReferenceEquals(selectedBefore, PrivateField("selectedFrame")) &&
                            HostState<uint>(selectedBefore, "pendingEvents") == 0,
                            "Aborted normal lifecycle proposal changed its source Host");
                        selectedProposal = PrivateCall("StageSelectedEventFrame", 1f / 128, 0f);
                        // Replacing an explicit input snapshot revokes the old
                        // proposal but preserves both the source and queued burst.
                        PrivateCall("SetSelectedVerificationInputs", new Vector3(2, 0, 0), 3d, 38u);
                        Require(CommitSelected() == 2 && ReferenceEquals(selectedBefore, PrivateField("selectedFrame")),
                            "Input replacement published a stale GPU/Host candidate");
                        selectedProposal = PrivateCall("StageSelectedEventFrame", 1f / 128, 0f);
                        phase = 16; afterFrame = Time.frameCount + 1;
                        break;
                    case 16:
                        int eventCommit = CommitSelected();
                        if (eventCommit == 0) break;
                        Require(eventCommit == 1 && HostState<uint>(PrivateField("selectedFrame"), "flags") == 2 &&
                            HostState<uint>(PrivateField("selectedFrame"), "pendingEvents") == 1,
                            "Normal real Host Spawn did not publish with the actual GPU ID/topology cohort");
                        var eventFrame = PrivateField("selectedFrame");
                        var eventCpu = eventFrame.GetType().GetField("cpu", PrivateInstance).GetValue(eventFrame);
                        Require((Vector3)eventCpu.GetType().GetField("position", PrivateInstance).GetValue(eventCpu) ==
                                new Vector3(2, 0, 0) &&
                            (double)eventCpu.GetType().GetField("rate", PrivateInstance).GetValue(eventCpu) == 3d &&
                            (uint)eventCpu.GetType().GetField("seed", PrivateInstance).GetValue(eventCpu) == 38u,
                            "Published input snapshot did not match the candidate's explicit inputs");
                        var spawnClaim = new object[] {null, null};
                        Require((NativeResult)PrivateCall("ClaimSelectedVerificationEvent", spawnClaim) == NativeResult.Ok &&
                            (uint)spawnClaim[1].GetType().GetField("Kind").GetValue(spawnClaim[1]) == 1,
                            "Normal-progress batch did not own an actual Spawn");
                        bool busyPrepare = false;
                        try { PrivateCall("StageSelectedFrame", 0.25f, 0f); }
                        catch (System.Reflection.TargetInvocationException exception)
                        { busyPrepare = exception.InnerException is InvalidOperationException &&
                            exception.InnerException.Message.Contains("Busy"); }
                        Require(busyPrepare, "UnACKed normal event did not block prepare");
                        Require((NativeResult)PrivateCall("AcknowledgeSelectedVerificationEvent", spawnClaim[0]) == NativeResult.Ok,
                            "Normal Spawn ACK failed");
                        // Actual GPU ID/plan -> topology -> core Ribbon consumer.
                        // A single node legitimately produces zero triangles.
                        var copiedRibbon = ((SpriteVertex[] vertices, uint[] indices))
                            PrivateCall("CopySelectedVerificationRibbon");
                        Require(copiedRibbon.vertices.Length == 0 && copiedRibbon.indices.Length == 0,
                            "Single-node topology fabricated Ribbon geometry");
                        selectedProposal = PrivateCall("StageSelectedFrame", 0.25f, 0f);
                        phase = 17; afterFrame = Time.frameCount + 1;
                        break;
                    case 17:
                        int lifeCommit = CommitSelected();
                        if (lifeCommit == 0) break;
                        Require(lifeCommit == 1, "Normal child expiry/GPU topology publication failed");
                        var destroyClaim = new object[] {null, null};
                        Require((NativeResult)PrivateCall("ClaimSelectedVerificationEvent", destroyClaim) == NativeResult.Ok &&
                            (uint)destroyClaim[1].GetType().GetField("Kind").GetValue(destroyClaim[1]) == 3 &&
                            (NativeResult)PrivateCall("AcknowledgeSelectedVerificationEvent", destroyClaim[0]) == NativeResult.Ok,
                            "Real Destroy event ordering/ACK failed");
                        var cleanupClaim = new object[] {null, null};
                        Require((NativeResult)PrivateCall("ClaimSelectedVerificationEvent", cleanupClaim) == NativeResult.Ok &&
                            (uint)cleanupClaim[1].GetType().GetField("Kind").GetValue(cleanupClaim[1]) == 2,
                            "Real cleanup Stop event missing");
                        runtime.StopSimulation();
                        Require((NativeResult)PrivateCall("AcknowledgeSelectedVerificationEvent", cleanupClaim[0]) ==
                            NativeResult.NotReady, "Stop kept a normal in-flight batch live");
                        runtime.ResetSimulation();
                        PrivateCall("BeginSelectedEventVerification");
                        selectedProposal = PrivateCall("StageSelectedEventFrame", 0f, 0f);
                        phase = 18; afterFrame = Time.frameCount + 1;
                        break;
                    case 18:
                        int resetEventCommit = CommitSelected();
                        if (resetEventCommit == 0) break;
                        Require(resetEventCommit == 1, "Fresh event family did not publish");
                        var resetClaim = new object[] {null, null};
                        Require((NativeResult)PrivateCall("ClaimSelectedVerificationEvent", resetClaim) == NativeResult.Ok,
                            "Fresh normal batch missing before reset");
                        runtime.ResetSimulation();
                        Require((NativeResult)PrivateCall("AcknowledgeSelectedVerificationEvent", resetClaim[0]) ==
                            NativeResult.NotReady, "Reset kept a normal in-flight batch live");
                        selectedProposal = selectedBefore = null;
                        selectedProposal=null;
                        runtime.StartSimulation();
                        phase=11; afterFrame=Time.frameCount+7;
                        break;
                    case 11:
                        Require(runtime.RuntimeExecuted, "Legacy playback did not resume after private reset");
                        Capture(true, "playmode-after-selected-reset-blue.png");
                        runtime.Dispose();
                        UnityEngine.Object.Destroy(emitter);
                        phase = 12; afterFrame = Time.frameCount + 5;
                        break;
                    case 12:
                        Require(emitter == null && LiberaGpuParticleRuntime.PendingRetirements == 0,
                            "Selected-generation resources did not retire after final consumers");
                        Finish();
                        break;
                }

            }
            catch (Exception e) { Fail(e); }
        }

        static void VerifyInactiveRecording()
        {
            const System.Reflection.BindingFlags flags =
                System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic;
            var runtimeType = typeof(LiberaGpuParticleRuntime);
            var source = runtimeType.GetField("resources", flags).GetValue(runtime);
            var sourceType = source.GetType();
            var record = runtimeType.GetMethod("RecordInactiveFrame", flags);
            Require(record != null, "Missing adapter-private inactive recording boundary");
            string[] stateNames = {"elapsed", "frame", "cursor", "spawnFraction", "dynamicSpawnFraction",
                "prevEmitterTransform", "hasPrevEmitterTransform"};
            var saved = new object[stateNames.Length];
            for (int i = 0; i < saved.Length; ++i)
            {
                saved[i] = runtimeType.GetField(stateNames[i], flags).GetValue(runtime);
            }
            int dispatches = runtime.DispatchCount, draws = runtime.DrawCount;
            var before = new LiberaGpuParticle[runtime.Capacity];
            runtime.ReadbackForDiagnostics(before);
            object pending = null, copied = null;
            try
            {
                if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute)
                {
                    bool rejected = false;
                    try { pending = record.Invoke(runtime, new object[] {1f / 128, 0u, 0u, Vector3.zero}); }
                    catch (System.Reflection.TargetInvocationException error)
                    {
                        rejected = error.InnerException is NotSupportedException;
                    }
                    Require(rejected, "Inactive recording must reject the no-fence fallback");
                }
                else
                {
                    var copier = Resources.Load<ComputeShader>("LiberaParticlePayloadCopy");
                    Require(copier != null, "Missing adapter payload copy shader");
                    copied = sourceType.GetMethod("RecordInactiveCopy", flags).Invoke(source, new object[] {copier, false});
                    var sourceParticles = (ComputeBuffer)sourceType.GetField("particles", flags).GetValue(source);
                    var copiedParticles = (ComputeBuffer)sourceType.GetField("particles", flags).GetValue(copied);
                    Require(!ReferenceEquals(sourceParticles, copiedParticles), "Inactive particles alias active storage");
                    var copiedValues = new LiberaGpuParticle[runtime.Capacity];
                    copiedParticles.GetData(copiedValues);
                    for (int i = 0; i < before.Length; ++i)
                    {
                        Require(before[i].Equals(copiedValues[i]), "Payload copy changed a particle");
                    }
                    foreach (string name in new[] {"custom", "mappings"})
                    {
                        var a = (ComputeBuffer)sourceType.GetField(name, flags).GetValue(source);
                        var b = (ComputeBuffer)sourceType.GetField(name, flags).GetValue(copied);
                        if (a == null)
                        {
                            Require(b == null, "Unexpected inactive mapping storage");
                            continue;
                        }
                        Require(!ReferenceEquals(a, b) && a.count == b.count && a.stride == b.stride,
                            "Inactive mutable buffer is not independent: " + name);
                        if (a.stride == 4)
                        {
                            var x = new uint[a.count]; var y = new uint[b.count];
                            a.GetData(x); b.GetData(y);
                            for (int i = 0; i < x.Length; ++i)
                            {
                                Require(x[i] == y[i], "Custom payload copy changed bits");
                            }
                        }
                        else
                        {
                            var x = new Vector4[a.count]; var y = new Vector4[b.count];
                            a.GetData(x); b.GetData(y);
                            for (int i = 0; i < x.Length; ++i)
                            {
                                Require(x[i].Equals(y[i]), "Field mapping copy changed values");
                            }
                        }
                    }
                    var sourceDraw = sourceType.GetProperty("Draw", flags).GetValue(source);
                    var copyDraw = sourceType.GetProperty("Draw", flags).GetValue(copied);
                    foreach (string name in new[] {"args", "sprite", "quad"})
                    {
                        Require(!ReferenceEquals(sourceDraw.GetType().GetField(name, flags).GetValue(sourceDraw),
                            copyDraw.GetType().GetField(name, flags).GetValue(copyDraw)), "Inactive presentation aliases " + name);
                    }
                    var spriteA = (ComputeBuffer)sourceDraw.GetType().GetField("sprite", flags).GetValue(sourceDraw);
                    var spriteB = (ComputeBuffer)copyDraw.GetType().GetField("sprite", flags).GetValue(copyDraw);
                    var spriteValuesA = new Vector4[spriteA.count]; var spriteValuesB = new Vector4[spriteB.count];
                    spriteA.GetData(spriteValuesA); spriteB.GetData(spriteValuesB);
                    for (int i = 0; i < spriteValuesA.Length; ++i)
                    {
                        Require(spriteValuesA[i].Equals(spriteValuesB[i]), "Sprite payload copy changed values");
                    }
                    var argsA = (ComputeBuffer)sourceDraw.GetType().GetField("args", flags).GetValue(sourceDraw);
                    var argsB = (ComputeBuffer)copyDraw.GetType().GetField("args", flags).GetValue(copyDraw);
                    var argsValuesA = new uint[5]; var argsValuesB = new uint[5];
                    argsA.GetData(argsValuesA); argsB.GetData(argsValuesB);
                    for (int i = 0; i < 5; ++i)
                    {
                        Require(argsValuesA[i] == argsValuesB[i], "Inactive indirect args changed");
                    }
                    pending = record.Invoke(runtime, new object[] {1f / 128, 0u, 0u, Vector3.zero});
                    VerifyExecutionTrace(pending, -1, 0);
                    var rejectedReceipt = sourceType.GetField("receipt", flags).GetValue(pending);
                    var rejectedWords = new uint[9];
                    ((ComputeBuffer)rejectedReceipt.GetType().GetField("state", flags).GetValue(rejectedReceipt)).GetData(rejectedWords);
                    Require((rejectedWords[0] & 2u) != 0, "Untracked legacy live particles must not acquire invented identities");
                    var pendingValues = new LiberaGpuParticle[runtime.Capacity];
                    ((ComputeBuffer)sourceType.GetField("particles", flags).GetValue(pending)).GetData(pendingValues);
                    bool advanced = false;
                    for (int i = 0; i < before.Length; ++i)
                    {
                        advanced |= before[i].alive != 0 && pendingValues[i].positionAge.w > before[i].positionAge.w;
                    }
                    Require(advanced, "Inactive recording did not execute the real generated Update");
                    // Replay an already acknowledged ordinal on the real bound
                    // kernel. Only scratch may change; failure must be sticky.
                    // The shared interpreter runs the Update packet again with the last ordinal.
                    var simulate = (ComputeShader)runtimeType.GetField("simulate", flags).GetValue(runtime);
                    var simulateKernel = (int)runtimeType.GetField("simulateKernel", flags).GetValue(runtime);
                    var packets = (ComputeBuffer[])runtimeType.GetField("instructions", flags).GetValue(runtime);
                    uint pass = (uint)sourceType.GetField("executionPasses", flags).GetValue(pending);
                    simulate.SetBuffer(simulateKernel, "_Particles", (ComputeBuffer)sourceType.GetField("particles", flags).GetValue(pending));
                    simulate.SetBuffer(simulateKernel, "_CustomData", (ComputeBuffer)sourceType.GetField("custom", flags).GetValue(pending));
                    simulate.SetBuffer(simulateKernel, "_Trace", (ComputeBuffer)sourceType.GetField("executionTrace", flags).GetValue(pending));
                    simulate.SetBuffer(simulateKernel, "_Instructions", packets[1]);
                    simulate.SetInt("_TraceCount", runtime.Capacity + 1);
                    simulate.SetInt("_TracePass", unchecked((int)pass));
                    simulate.SetInt("_SpawnCount", 0);
                    simulate.Dispatch(simulateKernel, (runtime.Capacity + 63) / 64, 1, 1);
                    var failedTrace = new Vector2Int[runtime.Capacity + 1];
                    ((ComputeBuffer)sourceType.GetField("executionTrace", flags).GetValue(pending)).GetData(failedTrace);
                    Require(failedTrace[runtime.Capacity].x != 0, "Duplicate real-kernel ordinal did not fail closed");
                }
                bool invalidRejected = false;
                try { record.Invoke(runtime, new object[] {-1f, 0u, 0u, Vector3.zero}); }
                catch (System.Reflection.TargetInvocationException error)
                {
                    invalidRejected = error.InnerException is ArgumentException;
                }
                Require(invalidRejected, "Invalid inactive frame was not rejected");
                Require(ReferenceEquals(source, runtimeType.GetField("resources", flags).GetValue(runtime)),
                    "Recording selected an inactive payload");
                var after = new LiberaGpuParticle[runtime.Capacity];
                runtime.ReadbackForDiagnostics(after);
                for (int i = 0; i < before.Length; ++i)
                {
                    Require(before[i].Equals(after[i]), "Inactive work changed active particles");
                }
                for (int i = 0; i < saved.Length; ++i)
                {
                    Require(Equals(saved[i], runtimeType.GetField(stateNames[i], flags).GetValue(runtime)), "Inactive work advanced " + stateNames[i]);
                }
                Require(runtime.DispatchCount == dispatches && runtime.DrawCount == draws,
                    "Inactive work changed active execution counters");
            }
            finally
            {
                if (copied != null) sourceType.GetMethod("Retire", flags).Invoke(copied, null);
                if (pending != null) sourceType.GetMethod("Retire", flags).Invoke(pending, null);
            }
        }

        static void VerifyInactiveBirth()
        {
            if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute) return;
            const System.Reflection.BindingFlags flags =
                System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic;
            var type = typeof(LiberaGpuParticleRuntime);
            var source = type.GetField("resources", flags).GetValue(runtime);
            object pending = null;
            IDisposable lease = null;
            try
            {
                uint start = (uint)runtime.Capacity - 1;
                uint count = (uint)Math.Min(2, runtime.Capacity);
                pending = type.GetMethod("RecordInactiveFrame", flags).Invoke(runtime,
                    new object[] {1f / 128, start, count, Vector3.zero});
                VerifyExecutionTrace(pending, (int)start, (int)count);
                var staged = new LiberaGpuParticle[runtime.Capacity];
                ((ComputeBuffer)source.GetType().GetField("particles", flags).GetValue(pending)).GetData(staged);
                Require(staged[start].alive != 0 && (count == 1 || staged[0].alive != 0),
                    "Inactive real generated Spawn did not handle the circular birth range");
                var ownerType = source.GetType();
                var receipt = ownerType.GetField("receipt", flags).GetValue(pending);
                var receiptType = receipt.GetType();
                var receiptWords = new uint[9];
                ((ComputeBuffer)receiptType.GetField("state", flags).GetValue(receipt)).GetData(receiptWords);
                var ids = new Vector2Int[runtime.Capacity];
                ((ComputeBuffer)receiptType.GetField("ids", flags).GetValue(receipt)).GetData(ids);
                Require(receiptWords[0] == 1 && receiptWords[3] == count && receiptWords[4] == 0 &&
                    receiptWords[5] == count && receiptWords[6] == 2 &&
                    (receiptWords[1] | receiptWords[2]) != 0 && (receiptWords[7] | receiptWords[8]) != 0 &&
                    ids[start] == new Vector2Int(1, 0) && (count == 1 || ids[0] == new Vector2Int(2, 0)),
                    "Real GPU receipt did not seal exact circular birth identities and source generation");
                object child = null;
                try
                {
                    var record = type.GetMethod("RecordInactiveFrameFrom", flags);
                    var arguments = new object[record.GetParameters().Length];
                    arguments[0]=pending; arguments[1]=1f/128; arguments[2]=0u;
                    arguments[3]=0u; arguments[4]=Vector3.zero;
                    for (int i=5;i<arguments.Length;++i) arguments[i]=Type.Missing;
                    child = record.Invoke(runtime,arguments);
                    var childReceipt = ownerType.GetField("receipt", flags).GetValue(child);
                    var childWords = new uint[9];
                    var childIds = new Vector2Int[runtime.Capacity];
                    ((ComputeBuffer)receiptType.GetField("state", flags).GetValue(childReceipt)).GetData(childWords);
                    ((ComputeBuffer)receiptType.GetField("ids", flags).GetValue(childReceipt)).GetData(childIds);
                    Require(childWords[0] == 1 && childWords[1] == receiptWords[1] && childWords[2] == receiptWords[2] &&
                        childWords[3] == count && childWords[5] == 0 && childWords[6] == 5 &&
                        (childWords[7] != receiptWords[7] || childWords[8] != receiptWords[8]),
                        "A real chained Update did not retain scope and advance source generation/nonce");
                    for (int i = 0; i < ids.Length; ++i)
                    {
                        Require(ids[i] == childIds[i], "Chained Update changed a stable identity");
                    }
                    Require((uint)ownerType.GetField("recordedFrame", flags).GetValue(child) ==
                        (uint)ownerType.GetField("recordedFrame", flags).GetValue(pending) + 1 &&
                        (float)ownerType.GetField("recordedTime", flags).GetValue(child) >
                        (float)ownerType.GetField("recordedTime", flags).GetValue(pending),
                        "A private chain reused legacy CPU uniform clocks");
                    bool frozenRejected = false;
                    try
                    {
                        receiptType.GetMethod("Record", flags).Invoke(childReceipt,
                            new object[] {Resources.Load<ComputeShader>("LiberaParticleReceipt"), pending, child, 0u, 0u, 1u, false});
                    }
                    catch (System.Reflection.TargetInvocationException exception)
                    {
                        frozenRejected = exception.InnerException is InvalidOperationException;
                    }
                    var sealedWords = (uint[])childWords.Clone();
                    ((ComputeBuffer)receiptType.GetField("state", flags).GetValue(childReceipt)).GetData(childWords);
                    Require(frozenRejected, "CPU recording reopened a frozen generation");
                    for (int i = 0; i < childWords.Length; ++i)
                        Require(childWords[i] == sealedWords[i], "Rejected replay damaged a finalized receipt");
                    var selectedWord = new uint[1];
                    ((ComputeBuffer)receiptType.GetField("selector", flags).GetValue(childReceipt)).GetData(selectedWord);
                    Require(selectedWord[0] == 6, "Finalized generation selector changed on rejected replay");
                    var parentAfter = new uint[9];
                    ((ComputeBuffer)receiptType.GetField("state", flags).GetValue(receipt)).GetData(parentAfter);
                    for (int i = 0; i < parentAfter.Length; ++i)
                    {
                        Require(parentAfter[i] == receiptWords[i], "A rejected child seal changed the parent receipt");
                    }
                }
                finally
                {
                    if (child != null) ownerType.GetMethod("Retire", flags).Invoke(child, null);
                }
                var active = new LiberaGpuParticle[runtime.Capacity];
                runtime.ReadbackForDiagnostics(active);
                foreach (var value in active)
                {
                    Require(value.alive == 0, "Inactive birth escaped into the active payload");
                }
                Require(!runtime.RuntimeExecuted && runtime.DispatchCount == 0 &&
                    (uint)type.GetField("frame", flags).GetValue(runtime) == 0 &&
                    ReferenceEquals(source, type.GetField("resources", flags).GetValue(runtime)),
                    "Inactive birth committed adapter execution state");
                lease = (IDisposable)ownerType.GetMethod("AcquireConsumer", flags).Invoke(pending, new object[] {true});
                var leaseType = lease.GetType();
                Require((bool)leaseType.GetProperty("IsCurrent", flags).GetValue(lease) &&
                    (bool)leaseType.GetProperty("IsImmutable", flags).GetValue(lease),
                    "Recorded candidate did not supply a current immutable payload lease");
                bool writeRejected = false;
                try { ownerType.GetMethod("BeginMutation", flags).Invoke(pending, null); }
                catch (System.Reflection.TargetInvocationException exception)
                {
                    writeRejected = exception.InnerException is InvalidOperationException;
                }
                Require(writeRejected, "A sealed candidate reopened producer mutation");
                runtime.StopSimulation();
                Require(!(bool)leaseType.GetProperty("IsCurrent", flags).GetValue(lease),
                    "Stop did not invalidate the pending source ticket");
                runtime.ResetSimulation(); // Initial active payload was already empty.
                var candidateBuffer = (ComputeBuffer)ownerType.GetField("particles", flags).GetValue(pending);
                var retained = new LiberaGpuParticle[runtime.Capacity];
                candidateBuffer.GetData(retained);
                for (int i = 0; i < staged.Length; ++i)
                {
                    Require(staged[i].Equals(retained[i]), "Stop/reset mutated an already leased candidate");
                }
                int queued = LiberaGpuParticleRuntime.PendingRetirements;
                ownerType.GetMethod("Retire", flags).Invoke(pending, null);
                Require(candidateBuffer.IsValid() && LiberaGpuParticleRuntime.PendingRetirements == queued,
                    "Retire released/enqueued resources before the final CPU consumer closed");
                lease.Dispose();
                lease = null;
                Require(candidateBuffer.IsValid() && LiberaGpuParticleRuntime.PendingRetirements > queued,
                    "CPU lease expiry was mistaken for GPU fence completion");
            }
            finally
            {
                if (pending != null) source.GetType().GetMethod("Retire", flags).Invoke(pending, null);
                lease?.Dispose();
            }
        }

        static void VerifyExecutionTrace(object pending, int start, int count)
        {
            const System.Reflection.BindingFlags flags =
                System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic;
            var type = pending.GetType();
            var trace = (ComputeBuffer)type.GetField("executionTrace", flags).GetValue(pending);
            uint passes = (uint)type.GetField("executionPasses", flags).GetValue(pending);
            Require(trace != null && passes != 0, "Missing real-kernel execution evidence");
            var values = new Vector2Int[runtime.Capacity + 1];
            // This wait is an actual GPU observation, not the CPU dispatch count.
            trace.GetData(values);
            Require(values[runtime.Capacity] == Vector2Int.zero, "GPU execution trace contains a sticky failure");
            for (int i = 0; i < runtime.Capacity; ++i)
            {
                bool born = count != 0 && (i + runtime.Capacity - start) % runtime.Capacity < count;
                Require(unchecked((uint)values[i].x) == passes, "A real kernel lane/pass did not complete");
                Require(values[i].y == (born ? 1 : 0), "Actual spawn admission differs from the requested births");
            }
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
                "\nAutomatic GPU spawn/update, camera framebuffer, reconfigure, disable, reenable, disposal and destroy: passed\nPending retirements: " +
                LiberaGpuParticleRuntime.PendingRetirements + "\nAsync compute: " + SystemInfo.supportsAsyncCompute +
                "\nPrivate selected-frame checks: " + (SelectedVerification ? "passed" : "not requested") + "\n");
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
            (selectedProposal as IDisposable)?.Dispose();
            (selectedSibling as IDisposable)?.Dispose();
            selectedLease?.Dispose(); secondSelectedLease?.Dispose();
            selectedProposal = selectedSibling = selectedBefore = null;
            selectedLease = secondSelectedLease = null;
            if (runtime != null) runtime.Dispose();
            if (emitter != null) UnityEngine.Object.Destroy(emitter);
            if (cameraObject != null) UnityEngine.Object.Destroy(cameraObject);
            if (target != null) { target.Release(); UnityEngine.Object.Destroy(target); }
            if (image != null) UnityEngine.Object.Destroy(image);
            if (material != null) UnityEngine.Object.Destroy(material);
        }
    }
}
