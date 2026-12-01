using System;
using System.Collections.Generic;
using System.Threading;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    public sealed partial class LibraGpuParticleRuntime
    {
        // Private validation subset only: immutable builtin-white billboard,
        // no generated producers, custom attributes, sprites or pixel program.
        // The reference is the commit point, NOT a global GPU selector write.
        sealed class CpuFrame
        {
            internal uint cursor, frame, pendingBurst, seed;
            internal float time, fraction;
            internal double dynamicFraction, rate;
            internal int dispatches;
            internal Vector3 position;
            internal Matrix4x4 emitter, previous;
            internal bool hasPrevious, dynamicMode;
        }

        // Explicit private GPU inputs, not a resampling of arbitrary mutable
        // engine settings. The input epoch invalidates proposals on replacement.
        sealed class SelectedInputs
        {
            internal readonly Vector3 position;
            internal readonly double rate;
            internal readonly uint seed;
            internal SelectedInputs(Vector3 position, double rate, uint seed)
            {
                this.position = position; this.rate = rate; this.seed = seed;
            }
        }

        sealed class SelectedFrame
        {
            internal readonly LibraGpuParticleResources owner;
            internal readonly CpuFrame cpu;
            internal readonly uint selector;
            internal readonly uint[] receipt;
            internal readonly LibraGpuVerificationHost host;
            internal readonly LibraGpuGenerationEpoch admission = new LibraGpuGenerationEpoch();
            internal readonly LibraGpuGenerationEpoch.Ticket scope;
            internal readonly Bounds bounds;
            internal readonly int layer, draws;
            internal readonly float size;
            internal readonly bool gpuRibbon;
#if UNITY_EDITOR || DEVELOPMENT_BUILD
            internal readonly GpuRibbonImage controlImage;
            internal readonly GpuRibbonSubmission controlSource;
            internal bool TerminalImageAllowed => controlImage!=null && host.RootControl && host.Terminal;
            internal SelectedFrame(LibraGpuParticleResources owner,CpuFrame cpu,uint selector,
                Bounds bounds,int layer,int draws,float size,LibraGpuVerificationHost host,uint[] receipt,
                GpuRibbonImage image,GpuRibbonSubmission source)
                : this(owner,cpu,selector,bounds,layer,draws,size,host,receipt,true)
            {
                controlImage=image; controlSource=source;
            }
#endif
            internal SelectedFrame(LibraGpuParticleResources owner, CpuFrame cpu, uint selector,
                Bounds bounds, int layer, int draws, float size, LibraGpuVerificationHost host, uint[] receipt = null,
                bool gpuRibbon = false)
            {
                this.owner = owner; this.cpu = cpu; this.selector = selector;
                this.bounds = bounds; this.layer = layer; this.draws = draws; this.size = size;
                this.receipt = receipt;
                this.host = host;
                this.gpuRibbon = gpuRibbon;
                scope = owner.scopeEpoch.Capture();
            }
        }

        sealed class SelectedLease : IDisposable
        {
            internal readonly SelectedFrame snapshot;
            readonly LibraGpuParticleRuntime runtime;
            readonly LibraGpuGenerationEpoch.Ticket admission;
            LibraGpuParticleResources.ConsumerLease physical;
            internal bool IsCurrent => physical != null && physical.IsCurrent && admission.IsCurrent &&
                ReferenceEquals(runtime.selectedFrame, snapshot) && snapshot.scope.IsCurrent &&
                (!snapshot.host.Terminal
#if UNITY_EDITOR || DEVELOPMENT_BUILD
                    || snapshot.TerminalImageAllowed
#endif
                );
            internal SelectedLease(LibraGpuParticleRuntime runtime, SelectedFrame frame)
            {
                this.runtime = runtime; snapshot = frame;
                admission = frame.admission.Capture();
                physical = frame.owner.AcquireConsumer(frame.selector != 0);
#if UNITY_EDITOR || DEVELOPMENT_BUILD
                try { frame.controlImage?.AcquireReader(); }
                catch { physical.Dispose(); physical=null; throw; }
#endif
            }
            public void Dispose()
            {
                if (physical==null) return;
                physical.Dispose(); physical=null;
#if UNITY_EDITOR || DEVELOPMENT_BUILD
                snapshot.controlImage?.DropReader();
#endif
            }
        }

        sealed class FrameProposal : IDisposable
        {
            internal SelectedFrame expected;
            internal LibraGpuParticleResources candidate;
            internal CpuFrame cpu;
            internal LibraGpuVerificationHost host;
            internal LibraGpuGenerationEpoch.Ticket scope, input;
            internal GraphicsFence fence;
            internal uint[] receiptWords, selectorWords, sourceAlive;
            internal uint[] identityWords, birthWords;
            internal uint[] ribbonWords;
            internal byte[] sourceParticles, candidateParticles;
            internal uint start, count;
            internal int capacity;
            internal int error, disposed;
            internal int pendingReadbacks;
            internal LibraGpuParticleResources.ConsumerLease sourcePin, candidatePin;
            internal float created;
            internal float delta;
            internal int retirementReservation = -1;
            internal void Request(ComputeBuffer buffer, Action<AsyncGPUReadbackRequest> receive)
            {
                Interlocked.Increment(ref pendingReadbacks);
                try
                {
                    AsyncGPUReadback.Request(buffer, request =>
                    {
                        try { receive(request); }
                        finally { Interlocked.Decrement(ref pendingReadbacks); }
                    });
                }
                catch { Interlocked.Decrement(ref pendingReadbacks); throw; }
            }
            internal void Receive(AsyncGPUReadbackRequest request, bool receipt)
            {
                if (Volatile.Read(ref disposed) != 0) return;
                try
                {
                    if (request.hasError) { Interlocked.Exchange(ref error, 1); return; }
                    var data = request.GetData<uint>();
                    if (data.Length != (receipt ? 9 : 1)) { Interlocked.Exchange(ref error, 1); return; }
                    var copy = new uint[data.Length];
                    data.CopyTo(copy); // Copy while native readback storage is valid.
                    if (receipt) Volatile.Write(ref receiptWords, copy);
                    else Volatile.Write(ref selectorWords, copy);
                }
                catch { Interlocked.Exchange(ref error, 1); }
            }
            internal void ReceiveSource(AsyncGPUReadbackRequest request)
            {
                if (Volatile.Read(ref disposed) != 0) return;
                try
                {
                    if (request.hasError) { Interlocked.Exchange(ref error, 1); return; }
                    var particles = request.GetData<LibraGpuParticle>();
                    if (particles.Length != capacity)
                    {
                        Interlocked.Exchange(ref error, 1);
                        return;
                    }
                    var copy = new uint[particles.Length];
                    for (int i = 0; i < copy.Length; ++i) copy[i] = particles[i].alive;
                    Volatile.Write(ref sourceAlive, copy);
                    var bytes = request.GetData<byte>();
                    var raw = new byte[bytes.Length];
                    bytes.CopyTo(raw);
                    Volatile.Write(ref sourceParticles, raw);
                }
                catch { Interlocked.Exchange(ref error, 1); }
            }
            internal void ReceivePayload(AsyncGPUReadbackRequest request, int kind)
            {
                if (Volatile.Read(ref disposed) != 0) return;
                try
                {
                    if (request.hasError) { Interlocked.Exchange(ref error, 1); return; }
                    if (kind == 0)
                    {
                        var data = request.GetData<byte>();
                        var copy = new byte[data.Length];
                        data.CopyTo(copy);
                        Volatile.Write(ref candidateParticles, copy);
                    }
                    else
                    {
                        var data = request.GetData<uint>();
                        var copy = new uint[data.Length];
                        data.CopyTo(copy);
                        if (kind == 1) Volatile.Write(ref identityWords, copy);
                        else if (kind == 2) Volatile.Write(ref birthWords, copy);
                        else Volatile.Write(ref ribbonWords, copy);
                    }
                }
                catch { Interlocked.Exchange(ref error, 1); }
            }
            public void Dispose()
            {
                if (Interlocked.Exchange(ref disposed, 1) != 0) return;
                candidate?.Retire();
                candidate = null;
                host = null; // Prepared CPU state only; do not cancel the shared logical scope.
                // Abort is not readback completion. Keep BOTH ends of the copy
                // alive until callbacks have relinquished native readback data.
                // Cleanup runs on the engine thread and still needs a GPU fence.
                if (Volatile.Read(ref pendingReadbacks) != 0)
                    LibraGpuRetirement.Retire(ReleasePins, true, () => Volatile.Read(ref pendingReadbacks) == 0);
                else ReleasePins();
                if (retirementReservation >= 0)
                {
                    publicationRetentions[retirementReservation] = null;
                    retirementReservation = -1;
                }
            }
            void ReleasePins()
            {
                sourcePin?.Dispose(); sourcePin = null;
                candidatePin?.Dispose(); candidatePin = null;
            }
        }

        SelectedFrame selectedFrame;
        SelectedInputs selectedInputs;
        readonly LibraGpuGenerationEpoch selectionInputs = new LibraGpuGenerationEpoch();
        readonly List<FrameProposal> selectedProposals = new List<FrameProposal>();
        // Bounded pre-reservation BEFORE native/GPU work. A post-publication
        // retirement exception keeps the entire proposal/cohort pinned here;
        // it must not escape as an ordinary "aborted" result or lose resources.
        static readonly FrameProposal[] publicationRetentions = new FrameProposal[32];
        static int ReservePublicationRetention(FrameProposal proposal)
        {
            for (int i = 0; i < publicationRetentions.Length; ++i)
                if (publicationRetentions[i] == null)
                {
                    publicationRetentions[i] = proposal;
                    return i;
                }
            throw new NotSupportedException("Private publication retirement reservations exhausted.");
        }
        int selectionThread;
        uint privateQueuedBurst;

        void RejectSelectedMutation()
        {
            if (selectedFrame != null)
                throw new NotSupportedException("Committed generation playback is private validation only; reset/reconfigure before legacy mutation.");
        }

        void CheckSelectionThread()
        {
            if (selectionThread != Thread.CurrentThread.ManagedThreadId)
                throw new InvalidOperationException("Generation selection requires its owning main thread.");
        }

        SelectedLease AcquireSelectedFrame()
        {
            CheckSelectionThread();
            var frame = selectedFrame ?? throw new InvalidOperationException("No selected particle frame.");
            if (frame.host.Terminal
#if UNITY_EDITOR || DEVELOPMENT_BUILD
                && !frame.TerminalImageAllowed
#endif
            )
                throw new InvalidOperationException("Terminal selected Host has no particle consumer admission.");
            var lease = new SelectedLease(this, frame);
            if (lease.IsCurrent) return lease;
            lease.Dispose();
            throw new InvalidOperationException("The selected particle frame is stale.");
        }

#if UNITY_EDITOR || DEVELOPMENT_BUILD
        void BeginSelectedVerification()
        {
            BeginSelectedVerificationCore(false);
        }
        void BeginSelectedEventVerification()
        {
            BeginSelectedVerificationCore(true);
        }
        void BeginSelectedGpuRibbonVerification()
        {
            BeginSelectedVerificationCore(true, true);
        }
        void BeginSelectedVerificationCore(bool lifecycleEvents, bool gpuRibbon = false, bool gpuOnly = false,
            LibraGpuVerificationHost rootHost = null)
        {
            if (!Application.isPlaying || !IsConfigured || running || selectedFrame != null || RuntimeExecuted || frame != 0 ||
                program.capacity > 4096 ||
                hasFieldMappings || proceduralMaterial != null || spriteAnimation != null ||
                drawTransformConnected || program.customFloatStride != 0 || program.emitterMatrix ||
                program.emitterDeltaMatrix || billboardMaterial.shader.name != "Libra/GPU Particle Billboard" ||
                billboardMaterial.GetInteger("_UsePixelProgram") != 0 ||
                !selectionInputs.Capture().IsCurrent ||
                (!gpuOnly && !SystemInfo.supportsAsyncGPUReadback) || !SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute)
                throw new NotSupportedException("Selected verification requires a fresh static-white builtin billboard and fences; CPU verification also requires async readback.");
            if (gpuRibbon && program.capacity > LibraGpuOrderedRibbon.MaxCapacity)
                throw new NotSupportedException("Private GPU sequential Ribbon capacity exceeds 256.");
            int draws = 0, simulationStage = 0;
            for (int i = 0; i < program.flow.Length; ++i)
            {
                if (program.flow[i].kind == "RenderBillboard")
                {
                    if (simulationStage != 2)
                        throw new NotSupportedException("Topology requires Spawn then Update before rendering.");
                    if (flowTextures[i] != Texture2D.whiteTexture || flowTextureFlags[i] != 0)
                        throw new NotSupportedException("Selected verification cannot freeze borrowed textures.");
                    draws++;
                }
                else if (draws != 0 || program.flow[i].kind != (simulationStage == 0 ? "Spawn" : "Update") ||
                    simulationStage >= 2)
                    throw new NotSupportedException("Topology requires exactly one Spawn then one Update.");
                else simulationStage++;
            }
            if (simulationStage != 2) throw new NotSupportedException("Topology requires complete simulation stages.");
            if (draws == 0) throw new NotSupportedException("Selected verification requires a billboard draw.");
            foreach (var source in fieldSources)
                if (source != null) throw new NotSupportedException("Selected verification cannot retain producer outputs.");
            if (program.resources.Length != draws)
                throw new NotSupportedException("Selected verification does not support simulation texture inputs.");
            var cpu = new CpuFrame {cursor = cursor, frame = frame, time = elapsed, fraction = spawnFraction,
                dynamicFraction = dynamicSpawnFraction, rate = dynamicSpawnRate >= 0 ? dynamicSpawnRate : spawnRate,
                dispatches = DispatchCount, position = transform.position, emitter = emitterTransform,
                previous = prevEmitterTransform, hasPrevious = hasPrevEmitterTransform,
                dynamicMode = dynamicSpawnRate >= 0, seed = emitterSeed};
            if (double.IsNaN(cpu.rate) || double.IsInfinity(cpu.rate) || cpu.rate < 0)
                throw new NotSupportedException("Selected verification requires a finite nonnegative spawn rate.");
            var host = rootHost ?? LibraGpuVerificationHost.Create(selectionInputs.Capture().Revision, lifecycleEvents);
            var baseline = new SelectedFrame(resources, cpu, 0, new Bounds(cpu.position, boundsSize),
                gameObject.layer, draws, billboardSizeScale, host, null, gpuRibbon);
            var inputs = new SelectedInputs(cpu.position, cpu.rate, cpu.seed);
            // All managed snapshot allocations precede material ownership.
            resources.recordedMaterial = new Material(billboardMaterial);
            resources.RequireStrictRetirement();
            resources.verificationHost = host;
            selectionThread = Thread.CurrentThread.ManagedThreadId;
            selectedInputs = inputs;
            selectedFrame = baseline;
        }

        void SetSelectedVerificationInputs(Vector3 position, double rate, uint seed)
        {
            CheckSelectionThread();
            var current = selectedFrame;
            if (current == null || current.host.Terminal || !current.scope.IsCurrent ||
                !current.admission.Capture().IsCurrent)
                throw new InvalidOperationException("No admitted private input session.");
            if (float.IsNaN(position.x) || float.IsInfinity(position.x) ||
                float.IsNaN(position.y) || float.IsInfinity(position.y) ||
                float.IsNaN(position.z) || float.IsInfinity(position.z) ||
                double.IsNaN(rate) || double.IsInfinity(rate) || rate < 0 ||
                !current.bounds.Contains(position))
                throw new ArgumentOutOfRangeException(nameof(position),
                    "Private inputs require finite values inside the explicit frozen bounds.");
            var next = new SelectedInputs(position, rate, seed);
            AbortSelectedProposals();
            if (!selectionInputs.Capture().IsCurrent)
                throw new InvalidOperationException("Private input admission exhausted.");
            selectedInputs = next; // Intent only; no selected CPU/VM/GPU mutation.
        }

        void QueueSelectedBurst(uint count)
        {
            CheckSelectionThread();
            if (selectedFrame == null || selectedFrame.host.Terminal)
                throw new InvalidOperationException("No emitting private selection session.");
            var admitted = Math.Min(count, (uint)program.capacity - privateQueuedBurst);
            if (admitted == 0) return;
            AbortSelectedProposals(); // Cancel proposals, not the committed GPU payload.
            if (!selectionInputs.Capture().IsCurrent)
                throw new InvalidOperationException("Private input admission exhausted.");
            privateQueuedBurst += admitted;
        }

        FrameProposal StageSelectedFrame(float delta, float emitting)
        {
            return StageSelectedFrameCore(delta, emitting, false);
        }

        FrameProposal StageSelectedForceFrame()
        {
            return StageSelectedFrameCore(0, 0, true);
        }
        FrameProposal StageSelectedEventFrame(float delta, float emitting)
        {
            return StageSelectedFrameCore(delta, emitting, false, true);
        }

        // A terminal control frame records the real GPU kernels/receipt, but
        // never admits particle drawing/readback. It does NOT fake dead data.
        FrameProposal StageSelectedFrameCore(float delta, float emitting, bool forceRoot, bool lifecyclePulse = false)
        {
            if (gpuPresentationOnly)
                throw new NotSupportedException("GPU presentation does not publish CPU Host/event cohorts.");
            CheckSelectionThread();
            if (!selectionInputs.Capture().IsCurrent)
                throw new InvalidOperationException("Private input admission exhausted.");
            selectedProposals.RemoveAll(value => Volatile.Read(ref value.disposed) != 0);
            if (selectedProposals.Count >= 2)
                throw new NotSupportedException("Private verification admits at most two pending proposals.");
            if (float.IsNaN(emitting) || float.IsInfinity(emitting) || emitting < 0 ||
                float.IsNaN(delta) || float.IsInfinity(delta) || delta < 0)
                throw new ArgumentOutOfRangeException(nameof(delta));
            using var source = AcquireSelectedFrame();
            var old = source.snapshot;
            var inputs = selectedInputs ?? throw new InvalidOperationException("Missing private input snapshot.");
            var amount = inputs.rate * Math.Min(delta, emitting) +
                (old.cpu.dynamicMode ? old.cpu.dynamicFraction : old.cpu.fraction);
            if (double.IsNaN(amount) || double.IsInfinity(amount))
                throw new ArgumentOutOfRangeException(nameof(delta));
            var whole = Math.Floor(amount);
            var count = forceRoot ? 0u : (uint)Math.Min(program.capacity, whole + privateQueuedBurst);
            var proposal = new FrameProposal {expected = old, scope = old.owner.scopeEpoch.Capture(),
                input = selectionInputs.Capture(), created = Time.realtimeSinceStartup,
                start = old.cpu.cursor, count = count, capacity = program.capacity, delta = delta};
            selectedProposals.Add(proposal);
            try
            {
                proposal.retirementReservation = ReservePublicationRetention(proposal);
                proposal.host = forceRoot ? old.host.PrepareForce(proposal.input.Revision) :
                    lifecyclePulse ? old.host.PrepareEvent(delta, proposal.input.Revision) :
                        old.host.Prepare(delta, proposal.input.Revision);
                proposal.sourcePin = old.owner.AcquireConsumer(old.selector != 0);
                var candidate = RecordInactiveFrameFrom(old.owner, delta, old.cpu.cursor, count, inputs.position,
                    (float)proposal.host.snapshot.effectTime, proposal.host, inputs.seed, old.cpu.emitter, old.gpuRibbon);
                proposal.candidate = candidate;
                proposal.candidatePin = candidate.AcquireConsumer(true);
                candidate.recordedMaterial = new Material(old.owner.recordedMaterial);
                candidate.recordedMaterial.EnableKeyword("LIBRA_GPU_COMMITTED_GENERATION");
                proposal.cpu = new CpuFrame {cursor = (old.cpu.cursor + count) % (uint)program.capacity,
                    frame = candidate.recordedFrame, time = candidate.recordedTime,
                    fraction = forceRoot || old.cpu.dynamicMode ? old.cpu.fraction : (float)(amount - whole),
                    dynamicFraction = !forceRoot && old.cpu.dynamicMode ? amount - whole : old.cpu.dynamicFraction,
                    rate = inputs.rate, dispatches = checked(old.cpu.dispatches + (int)candidate.executionPasses),
                    pendingBurst = 0, position = inputs.position, emitter = candidate.recordedEmitter,
                    previous = candidate.recordedEmitter, hasPrevious = true, dynamicMode = old.cpu.dynamicMode,
                    seed = inputs.seed};
                candidate.MarkSubmitted();
                proposal.Request(candidate.receipt.state, request => proposal.Receive(request, true));
                proposal.Request(candidate.receipt.selector, request => proposal.Receive(request, false));
                proposal.Request(old.owner.particles, proposal.ReceiveSource);
                proposal.Request(candidate.particles, request => proposal.ReceivePayload(request, 0));
                proposal.Request(candidate.receipt.ids, request => proposal.ReceivePayload(request, 1));
                proposal.Request(candidate.receipt.planned, request => proposal.ReceivePayload(request, 2));
                if (old.gpuRibbon)
                    proposal.Request(candidate.ribbon.state, request => proposal.ReceivePayload(request, 3));
                proposal.fence = Graphics.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation,
                    SynchronisationStageFlags.AllGPUOperations);
                return proposal;
            }
            catch { proposal.Dispose(); throw; }
        }

        // 0=pending, 1=committed, 2=aborted. No waiting/readback is performed here.
        int TryCommitSelectedFrame(FrameProposal proposal)
        {
            CheckSelectionThread();
            if (gpuPresentationOnly)
                throw new NotSupportedException("GPU image selection/fence completion cannot publish CPU Host clocks or events.");
            if (proposal == null || Volatile.Read(ref proposal.disposed) != 0) return 2;
            if (!ReferenceEquals(selectedFrame, proposal.expected) || !proposal.scope.IsCurrent ||
                !proposal.input.IsCurrent || Volatile.Read(ref proposal.error) != 0 ||
                Time.realtimeSinceStartup - proposal.created > 10)
            {
                proposal.Dispose();
                return 2;
            }
            var words = Volatile.Read(ref proposal.receiptWords);
            var target = Volatile.Read(ref proposal.selectorWords);
            var sourceAlive = Volatile.Read(ref proposal.sourceAlive);
            try
            {
                if (words == null || target == null || sourceAlive == null ||
                    Volatile.Read(ref proposal.pendingReadbacks) != 0 || !proposal.fence.passed) return 0;
            }
            catch { proposal.Dispose(); return 2; }
            var candidate = proposal.candidate;
            var receipt = candidate.receipt;
            uint births = 0;
            for (int i = 0; i < sourceAlive.Length; ++i)
            {
                if (sourceAlive[i] > 1 || (proposal.expected.selector == 0 && sourceAlive[i] != 0))
                {
                    proposal.Dispose();
                    return 2;
                }
                if (sourceAlive[i] == 0 && ((uint)i + (uint)sourceAlive.Length - proposal.start) %
                    (uint)sourceAlive.Length < proposal.count) births++;
            }
            var prior = proposal.expected.receipt;
            ulong last = prior == null ? 0 : (ulong)prior[3] | ((ulong)prior[4] << 32);
            if (last > (ulong)long.MaxValue - births)
            {
                proposal.Dispose();
                return 2;
            }
            last += births;
            if (words[0] != 1 || words[1] != (uint)receipt.scope || words[2] != (uint)(receipt.scope >> 32) ||
                words[3] != (uint)last || words[4] != (uint)(last >> 32) || words[5] != births ||
                words[6] != receipt.sourceSelector || words[7] != (uint)receipt.nonce ||
                words[8] != (uint)(receipt.nonce >> 32) || target[0] != receipt.TargetSelector ||
                !proposal.scope.IsCurrent || !proposal.input.IsCurrent)
            {
                proposal.Dispose();
                return 2;
            }
            var previous = selectedFrame;
            if (previous.gpuRibbon && !LibraGpuOrderedRibbon.Matches(
                Volatile.Read(ref proposal.ribbonWords), words, target[0], proposal.capacity))
            {
                proposal.Dispose();
                return 2; // GPU mesh failure publishes neither Host/events nor particle cohort.
            }
            var required = new uint[] {1, (uint)receipt.scope, (uint)(receipt.scope >> 32),
                (uint)last, (uint)(last >> 32), births, receipt.sourceSelector,
                (uint)receipt.nonce, (uint)(receipt.nonce >> 32)};
            if (proposal.host == null || !proposal.host.PrepareTopology(previous.host, proposal.sourceParticles, proposal.candidateParticles,
                proposal.identityWords, proposal.birthWords, proposal.capacity, proposal.start, proposal.count,
                previous.selector, words))
            {
                proposal.Dispose();
                return 2;
            }
            if (proposal.retirementReservation < 0 || proposal.retirementReservation >= publicationRetentions.Length ||
                !ReferenceEquals(publicationRetentions[proposal.retirementReservation], proposal) ||
                !ReferenceEquals(candidate.verificationHost, proposal.host) ||
                proposal.host == null || proposal.host.snapshot.effectTime != proposal.host.snapshot.realTime ||
                proposal.host.snapshot.realTime != previous.host.snapshot.realTime + proposal.delta ||
                proposal.host.snapshot.effectTime != previous.host.snapshot.effectTime + proposal.delta ||
                proposal.host.snapshot.realDelta != proposal.delta || proposal.host.snapshot.effectDelta != proposal.delta ||
                proposal.host.snapshot.timeScale != 1 || (float)proposal.host.snapshot.effectTime != proposal.cpu.time ||
                !proposal.host.Validate(previous.host, proposal.input.Revision, previous.selector,
                    words, required, target[0]))
            {
                proposal.Dispose();
                return 2;
            }
            var next = new SelectedFrame(candidate, proposal.cpu, target[0], previous.bounds,
                previous.layer, previous.draws, previous.size, proposal.host, words, previous.gpuRibbon);
            // Owning-main-thread critical section: no callbacks/engine calls or
            // allocations between scalar mirrors and the single reference swap.
            resources = candidate;
            cursor = next.cpu.cursor; frame = next.cpu.frame; elapsed = next.cpu.time;
            spawnFraction = next.cpu.fraction; dynamicSpawnFraction = next.cpu.dynamicFraction;
            prevEmitterTransform = next.cpu.previous; hasPrevEmitterTransform = next.cpu.hasPrevious;
            DispatchCount = next.cpu.dispatches; RuntimeExecuted = true;
            privateQueuedBurst = next.cpu.pendingBurst;
            selectedFrame = next; // The CPU/selector/payload publication point.
            proposal.candidate = null;
            var reservation = proposal.retirementReservation;
            proposal.retirementReservation = -1; // Transfer to the post-commit retirement boundary.
            previous.admission.Close();
            try
            {
                proposal.Dispose();
                previous.owner.Retire(); // Never cancels descendants' Host/scope.
                publicationRetentions[reservation] = null;
            }
            catch (Exception exception)
            {
                // Already published. Preserve the pre-reserved pin, do NOT
                // report rollback. No SDK call occurs inside the commit gate.
                try { Debug.LogError("Private selected cohort committed; old retirement quarantined: " + exception); }
                catch { }
            }
            // Presentation bounds/material stay frozen. Explicit emitter
            // inputs are already in the CPU/GPU snapshot; no fallible
            // submission Update is needed after publication.
            return 1;
        }

        NativeResult ClaimSelectedVerificationEvent(out LibraGpuVerificationHost.EventCursor cursor,
            out NativeSpawnableHostEvent data)
        {
            CheckSelectionThread();
            cursor = default;
            data = default;
            var current = selectedFrame;
            return current != null && current.scope.IsCurrent && current.admission.Capture().IsCurrent
                ? current.host.Claim(out cursor, out data) : NativeResult.NotReady;
        }
        (SpriteVertex[] vertices, uint[] indices) CopySelectedVerificationRibbon()
        {
            using var lease = AcquireSelectedFrame();
            if (lease.snapshot.controlImage!=null)
                throw new NotSupportedException("Small control receipts provide no CPU particle/topology mirror.");
            return lease.snapshot.host.CopyRibbon(lease.snapshot.owner.particles.count);
        }

        NativeResult AcknowledgeSelectedVerificationEvent(ref LibraGpuVerificationHost.EventCursor cursor)
        {
            CheckSelectionThread();
            var current = selectedFrame;
            return current != null && current.scope.IsCurrent && current.admission.Capture().IsCurrent
                ? current.host.Acknowledge(ref cursor) : NativeResult.NotReady;
        }
#endif

        void DrawSelectedFrame(Camera camera)
        {
            // GPU Ribbon is submitted ONLY by the isolated explicit command
            // buffer consumer, never the deferred scene-camera submission path.
            if (selectedFrame?.gpuRibbon == true) return;
            if (selectedFrame?.host.Terminal == true) return;
            using var lease = AcquireSelectedFrame();
            var snapshot = lease.snapshot;
            if (snapshot.selector == 0) return; // Fresh empty legacy baseline, not GPU proof.
            var owner = snapshot.owner;
            properties.SetBuffer(DrawParticlesId, owner.particles);
            properties.SetBuffer("LibraGpuCustomBuffer", owner.custom);
            properties.SetBuffer("_LibraSpriteData", owner.Draw.sprite);
            properties.SetBuffer("_LibraSelectedReceipt", owner.receipt.state);
            properties.SetBuffer("_LibraSelectedSelector", owner.receipt.selector);
            properties.SetInteger("_LibraExpectedSelector", unchecked((int)snapshot.selector));
            properties.SetTexture(TextureId, Texture2D.whiteTexture);
            properties.SetFloat(SizeScaleId, snapshot.size);
            properties.SetFloat("_LibraSpriteEnabled", 0);
            properties.SetFloat("_LibraGpuTexturePremultiplied", 0);
            properties.SetFloat("_LibraGpuTextureFlipY", 0);
            properties.SetVector(DrawRow0Id, Matrix4x4.identity.GetRow(0));
            properties.SetVector(DrawRow1Id, Matrix4x4.identity.GetRow(1));
            properties.SetVector(DrawRow2Id, Matrix4x4.identity.GetRow(2));
            properties.SetVector(DrawRow3Id, Matrix4x4.identity.GetRow(3));
            for (int i = 0; i < snapshot.draws; ++i)
            {
                if (!lease.IsCurrent) return;
                owner.MarkSubmitted();
                Graphics.DrawMeshInstancedIndirect(owner.Draw.quad, 0, owner.recordedMaterial, snapshot.bounds,
                    owner.Draw.args, 0, properties, ShadowCastingMode.Off, false, snapshot.layer, camera);
                DrawCount++;
            }
        }

        void CloseSelectedFrame()
        {
            AbortSelectedProposals();
            var previous = selectedFrame;
            selectedFrame = null;
            gpuPresentationOnly = false;
            gpuRibbonSettings = null;
            gpuPresentationRoot = null;
            previous?.admission.Close();
            previous?.host.Cancel();
            RetireGpuControlFrame(previous);
            selectedInputs = null;
            privateQueuedBurst = 0;
        }

        void AbortSelectedProposals()
        {
            if (selectedFrame != null) CheckSelectionThread();
            InvalidateGpuControlReceipts();
            selectionInputs.Invalidate();
            foreach (var proposal in selectedProposals) proposal.Dispose();
            selectedProposals.Clear();
        }

        void ResetSelectedFrame()
        {
            CheckSelectionThread();
            AbortSelectedProposals();
            // Allocate the ENTIRE empty legacy payload before touching the old
            // snapshot. Do not call Configure: its post-release sprite setup can
            // still fail and would make reset partially destructive.
            ComputeBuffer particles = null, custom = null, args = null, sprite = null;
            Mesh quad = null;
            LibraGpuParticleResources replacement;
            MaterialPropertyBlock nextProperties;
            try
            {
                particles = new ComputeBuffer(program.capacity, 80);
                particles.SetData(new LibraGpuParticle[program.capacity]);
                custom = new ComputeBuffer(1, 4);
                custom.SetData(new uint[1]);
                sprite = new ComputeBuffer(1, 16);
                sprite.SetData(new Vector4[1]);
                quad = CreateSpriteQuad(1);
                args = new ComputeBuffer(1, 20, ComputeBufferType.IndirectArguments);
                args.SetData(new uint[] {quad.GetIndexCount(0), (uint)program.capacity,
                    quad.GetIndexStart(0), quad.GetBaseVertex(0), 0});
                replacement = new LibraGpuParticleResources(particles, custom, null, args, quad, sprite);
                nextProperties = new MaterialPropertyBlock();
                nextProperties.SetBuffer(DrawParticlesId, particles);
                nextProperties.SetBuffer("LibraGpuCustomBuffer", custom);
                nextProperties.SetInt("LibraGpuCustomStride", 0);
                nextProperties.SetBuffer("_LibraSpriteData", sprite);
                nextProperties.SetFloat("_LibraSpriteEnabled", 0);
            }
            catch
            {
                particles?.Release(); custom?.Release(); args?.Release(); sprite?.Release();
                if (quad != null) DestroyOwnedObject(quad);
                throw;
            }
            var previous = selectedFrame;
            billboardSubmission.Clear();
            resources = replacement;
            properties = nextProperties;
            cursor = frame = 0; elapsed = spawnFraction = 0;
            dynamicSpawnFraction = 0; dynamicSpawnRate = -1;
            RuntimeExecuted = false; DispatchCount = DrawCount = 0;
            privateQueuedBurst = 0;
            prevEmitterTransform = Matrix4x4.identity; hasPrevEmitterTransform = false;
            selectedInputs = null;
            selectedFrame = null; // Return to a fresh, empty legacy scope.
            gpuPresentationOnly = false;
            gpuRibbonSettings = null;
            gpuPresentationRoot = null;
            previous.admission.Close();
            previous.host.Cancel();
            RetireGpuControlFrame(previous);
            previous.owner.CloseScope();
            previous.owner.Retire();
        }
    }
}
