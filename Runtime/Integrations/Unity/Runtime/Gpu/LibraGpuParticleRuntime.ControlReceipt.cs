using System;
using System.Collections.Generic;
using System.Threading;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    public sealed partial class LibraGpuParticleRuntime
    {
        void InvalidateGpuControlReceipts()
        {
#if UNITY_EDITOR || DEVELOPMENT_BUILD
            gpuControlEnabled=false;
            foreach (var pending in gpuControlPending.ToArray()) pending.Dispose();
#endif
        }
        void RetireGpuControlFrame(SelectedFrame frame)
        {
#if UNITY_EDITOR || DEVELOPMENT_BUILD
            frame?.controlImage?.Dispose();
            frame?.controlSource?.Dispose();
#endif
        }
#if UNITY_EDITOR || DEVELOPMENT_BUILD
        bool gpuControlEnabled,gpuControlFault;
        float gpuControlMaxDelay;
        readonly List<ControlPending> gpuControlPending=new List<ControlPending>();

        // No callback publishes. GPU->CPU traffic is exactly one 16-uint (64B)
        // CONTROL receipt per attempted simulation generation, never draw data.
        sealed class ControlPending : IDisposable
        {
            static readonly ControlPending[] retained=new ControlPending[16];
            internal readonly LibraGpuParticleRuntime runtime;
            internal readonly SelectedFrame expected;
            internal readonly LibraGpuGenerationEpoch.Ticket input,scope;
            internal readonly double created=Now();
            readonly float maxDelaySeconds;
            internal readonly float delta;
            internal GpuRibbonSubmission source;
            internal GpuRibbonImage image;
            internal LibraGpuVerificationHost host;
            internal SelectedFrame oldAfterCommit;
            internal CpuFrame cpu;
            internal uint[] words,expectedWords;
            internal int done,error;
            internal bool disposed,committed,quarantined;
            bool readPin,requested,drained;
            int slot=-1;
            static double Now() => (double)System.Diagnostics.Stopwatch.GetTimestamp()/System.Diagnostics.Stopwatch.Frequency;
            internal bool Expired => Now()-created>maxDelaySeconds;
            internal bool NotificationCompleted => Volatile.Read(ref done)!=0;
            internal bool Admitted => expected!=null && !disposed && runtime.gpuControlEnabled && !runtime.gpuControlFault &&
                ReferenceEquals(runtime.selectedFrame,expected) && input.IsCurrent && scope.IsCurrent &&
                expected.admission.Capture().IsCurrent && !expected.host.Terminal &&
                !Expired;
            internal ControlPending(LibraGpuParticleRuntime runtime,float delta,uint count,Vector3 position,
                Matrix4x4 projection,bool rejected,bool forceRoot=false)
            {
                this.runtime=runtime; this.delta=delta; maxDelaySeconds=runtime.gpuControlMaxDelay;
                runtime.CheckSelectionThread();
                expected=runtime.selectedFrame; input=runtime.selectionInputs.Capture();
                scope=expected?.scope ?? default;
                if (!Admitted || expected.controlImage==null || expected.host.snapshot.pendingEvents!=0 ||
                    (expected.host.snapshot.flags&2)!=0)
                    throw new NotSupportedException("Control receipts require the admitted clock/root subset, not lifecycle/topology/child events.");
                if (forceRoot && (!expected.host.RootControl || delta!=0 || count!=0))
                    throw new NotSupportedException("Only authored root-control supports zero-time zero-birth termination.");
                if (runtime.gpuControlPending.Count>=2)
                    throw new NotSupportedException("Two control receipts already pending; retain the old frame, do not enqueue/wait.");
                if (float.IsNaN(delta) || float.IsInfinity(delta) || delta<0)
                    throw new ArgumentOutOfRangeException(nameof(delta));
                runtime.ValidateSimulationFrame(delta,expected.cpu.cursor,count,position,true);
                for (int i=0;i<retained.Length;++i)
                    if (retained[i]==null) { slot=i; retained[i]=this; break; }
                if (slot<0) throw new NotSupportedException("Control readback retention capacity exhausted.");
                try
                {
                    runtime.gpuControlPending.Add(this);
                    host=forceRoot?expected.host.PrepareForce(input.Revision):expected.host.Prepare(delta,input.Revision);
                    uint requiredFlags=expected.host.RootControl?(forceRoot?5u:4u):0u;
                    if (host.snapshot.pendingEvents!=(forceRoot?1u:0u) || host.snapshot.flags!=requiredFlags)
                        throw new NotSupportedException("Control candidate event/ownership mode was not audited.");
                    source=new GpuRibbonSubmission(runtime,expected.controlSource,delta,expected.cpu.cursor,
                        count,position,rejected,(float)host.snapshot.effectTime,forceRoot);
                    var owner=source.owner; owner.verificationHost=host;
                    image=new GpuRibbonImage(runtime,expected.controlImage,source,projection,true,forceRoot);
                    var receipt=owner.receipt;
                    var policy=(uint)(runtime.gpuRibbonSettings.capacity|((runtime.gpuRibbonSettings.planes-1)<<9)|
                        ((runtime.gpuRibbonSettings.hasProfile?1:0)<<10)|(runtime.gpuRibbonSettings.trailPoints<<11));
                    if (forceRoot) policy|=1u<<15;
                    expectedWords=new[] {(uint)receipt.scope,(uint)(receipt.scope>>32),(uint)receipt.nonce,
                        (uint)(receipt.nonce>>32),receipt.sourceSelector,receipt.TargetSelector,
                        BitConverter.ToUInt32(BitConverter.GetBytes((float)host.snapshot.effectTime),0),policy};
                    cpu=new CpuFrame { cursor=(expected.cpu.cursor+count)%(uint)runtime.program.capacity,
                        frame=owner.recordedFrame,time=owner.recordedTime,fraction=expected.cpu.fraction,
                        dynamicFraction=expected.cpu.dynamicFraction,rate=expected.cpu.rate,
                        dispatches=checked(expected.cpu.dispatches+(int)owner.executionPasses),
                        position=position,emitter=owner.recordedEmitter,previous=owner.recordedEmitter,
                        hasPrevious=true,dynamicMode=expected.cpu.dynamicMode,seed=expected.cpu.seed };
                    if (!Admitted)
                    {
                        if (Expired) throw new TimeoutException("GPU control staging exceeded its explicit notification deadline.");
                        throw new InvalidOperationException("GPU control staging exceeded its deadline or lost admission before notification request.");
                    }
                    image.AcquireReader(); readPin=true;
                    requested=true; // Request exceptions may still have queued work: keep pin.
                    AsyncGPUReadback.Request(image.controlReceipt,Receive);
                    LibraGpuRetirement.PollControlReceipt(Pump);
                }
                catch
                {
                    Dispose();
                    if (requested)
                    {
                        // Callback may still arrive; its buffer MUST survive.
                        // If scheduling itself fails static retention is bounded.
                        try { LibraGpuRetirement.PollControlReceipt(Pump); }
                        catch { quarantined=true; runtime.gpuControlFault=true; }
                    }
                    throw;
                }
            }
            void Receive(AsyncGPUReadbackRequest request)
            {
                // Data copy only; no native Host, engine cleanup or publication.
                try
                {
                    if (request.hasError) { Volatile.Write(ref error,1); return; }
                    var data=request.GetData<uint>();
                    if (data.Length!=16) { Volatile.Write(ref error,1); return; }
                    var copy=new uint[16]; data.CopyTo(copy);
                    Volatile.Write(ref words,copy);
                }
                catch { Volatile.Write(ref error,1); }
                finally { Volatile.Write(ref done,1); }
            }
            internal bool Pump()
            {
                runtime.CheckSelectionThread();
                if (quarantined) return true;
                try
                {
                    if (!disposed && !Admitted) disposed=true; // Timeout/stop/reset/stale; never late commit.
                    if (!drained && (!requested || NotificationCompleted))
                    {
                        if (readPin) { image.DropReader(); readPin=false; }
                        drained=true;
                    }
                    if (!disposed || !drained) return false;
                    if (oldAfterCommit!=null) return true; // Explicit post-commit quarantine.
                    image?.Dispose(); source?.Dispose();
                    image=null; source=null; host=null;
                    if (slot>=0) { retained[slot]=null; slot=-1; }
                    runtime.gpuControlPending.Remove(this);
                    return true;
                }
                catch
                {
                    quarantined=true; runtime.gpuControlFault=true;
                    Debug.LogError("GPU control receipt retirement failed; full bounded cohort retained.");
                    return true;
                }
            }
            public void Dispose()
            {
                runtime.CheckSelectionThread(); disposed=true; Pump();
            }
        }

        void BeginGpuRibbonControlClock(LibraGpuRibbonSettings settings,float maxDelaySeconds)
        {
            BeginGpuRibbonControlCore(settings,maxDelaySeconds,null);
        }
        void BeginGpuRibbonControlRoot(LibraGpuRibbonSettings settings,float maxDelaySeconds,byte[] authoredRootBytecode)
        {
            if (selectedFrame!=null || !IsConfigured || RuntimeExecuted || running)
                throw new NotSupportedException("Root control requires a fresh configured, unstarted GPU owner.");
            var host=LibraGpuVerificationHost.CreateRoot(authoredRootBytecode,selectionInputs.Capture().Revision);
            BeginGpuRibbonControlCore(settings,maxDelaySeconds,host);
        }
        void BeginGpuRibbonControlCore(LibraGpuRibbonSettings settings,float maxDelaySeconds,LibraGpuVerificationHost rootHost)
        {
            if (!SystemInfo.supportsAsyncGPUReadback || float.IsNaN(maxDelaySeconds) ||
                float.IsInfinity(maxDelaySeconds) || maxDelaySeconds<=0 || maxDelaySeconds>10)
                throw new NotSupportedException("Control plane needs async readback and an explicit deadline in (0,10] seconds.");
            if (rootHost==null) LibraGpuVerificationHost.RequireControlClock();
            BeginGpuRibbonPresentationCore(settings,rootHost);
            var old=selectedFrame;
            var image=new GpuRibbonImage(this);
            try
            {
                var root=new SelectedFrame(old.owner,old.cpu,0,old.bounds,old.layer,old.draws,old.size,old.host,null,image,null);
                gpuControlMaxDelay=maxDelaySeconds; gpuControlFault=false; gpuControlEnabled=true;
                selectedFrame=root; old.admission.Close(); // Known empty baseline, no fabricated success.
            }
            catch { image.Dispose(); throw; }
        }
        ControlPending StageGpuRibbonControlClock(float delta,uint count,Vector3 position,Matrix4x4 projection)
            => new ControlPending(this,delta,count,position,projection,false);
        ControlPending StageRejectedGpuRibbonControlClock(float delta,uint count,Vector3 position,Matrix4x4 projection)
            => new ControlPending(this,delta,count,position,projection,true);
        ControlPending StageGpuRibbonControlRootTermination(Matrix4x4 projection)
            => new ControlPending(this,0,0,selectedFrame?.cpu.position ?? Vector3.zero,projection,false,true);
        ControlPending StageRejectedGpuRibbonControlRootTermination(Matrix4x4 projection)
            => new ControlPending(this,0,0,selectedFrame?.cpu.position ?? Vector3.zero,projection,true,true);

        // 0=pending (never wait), 1=published, 2=rejected. No payload readback.
        int TryCommitGpuRibbonControlClock(ControlPending pending)
        {
            CheckSelectionThread();
            if (pending==null || !ReferenceEquals(pending.runtime,this)) return 2;
            pending.Pump();
            if (!pending.Admitted) { pending.Dispose(); return 2; }
            if (!pending.NotificationCompleted) return 0;
            if (Volatile.Read(ref pending.error)!=0 || pending.words==null)
            { pending.Dispose(); return 2; }
            if (!pending.image.Complete()) return 0; // Nonblocking final-composition fence poll.
            var actual=Volatile.Read(ref pending.words);
            if (pending.expectedWords[4]!=(pending.expected.selector==0?2u:pending.expected.selector))
            { pending.Dispose(); return 2; }
            bool valid=pending.host.RootControl ?
                pending.host.ValidateControlRoot(pending.expected.host,pending.input.Revision,actual,pending.expectedWords) :
                pending.host.ValidateControlClock(pending.expected.host,pending.input.Revision,actual,pending.expectedWords);
            if (!valid)
            { pending.Dispose(); return 2; }
            var receipt=new uint[9]; Array.Copy(actual,2,receipt,0,9);
            var old=selectedFrame; var owner=pending.source.owner;
            var next=new SelectedFrame(owner,pending.cpu,actual[11],old.bounds,old.layer,old.draws,old.size,
                pending.host,receipt,pending.image,pending.source);
            if (!pending.Admitted || !pending.scope.IsCurrent || !ReferenceEquals(owner.verificationHost,pending.host))
            { pending.Dispose(); return 2; }
            pending.oldAfterCommit=old; // Pre-reserved retention BEFORE the no-fail swap.
            resources=owner; cursor=next.cpu.cursor; frame=next.cpu.frame; elapsed=next.cpu.time;
            spawnFraction=next.cpu.fraction; dynamicSpawnFraction=next.cpu.dynamicFraction;
            prevEmitterTransform=next.cpu.previous; hasPrevEmitterTransform=next.cpu.hasPrevious;
            DispatchCount=next.cpu.dispatches; RuntimeExecuted=true; privateQueuedBurst=0;
            selectedFrame=next; // SINGLE Host/CPU/receipt/image publication point.
            pending.committed=true; pending.disposed=true;
            pending.image=null; pending.source=null; pending.host=null;
            try
            {
                old.admission.Close();
                old.controlImage?.Dispose();
                if (old.controlSource!=null) old.controlSource.Dispose();
                else old.owner.Retire();
                pending.oldAfterCommit=null;
                pending.Pump();
                foreach (var other in gpuControlPending.ToArray())
                    if (!ReferenceEquals(other,pending) && ReferenceEquals(other.expected,old)) other.Dispose();
            }
            catch
            {
                gpuControlFault=true;
                Debug.LogError("GPU control clock committed; old cohort retirement quarantined, not rolled back.");
            }
            return 1;
        }
        SelectedLease AcquireGpuRibbonControlFrame()
        {
            if (!gpuControlEnabled || selectedFrame?.controlImage==null)
                throw new InvalidOperationException("No admitted private GPU control/image frame.");
            return AcquireSelectedFrame();
        }
#endif
    }
}
