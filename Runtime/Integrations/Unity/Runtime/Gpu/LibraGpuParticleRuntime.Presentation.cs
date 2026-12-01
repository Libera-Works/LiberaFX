using System;
using System.Threading;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LibraGpuParticleRuntime
    {
        bool gpuPresentationOnly;
        LibraGpuRibbonSettings gpuRibbonSettings;
        SelectedFrame gpuPresentationRoot;
#if UNITY_EDITOR || DEVELOPMENT_BUILD
        // A recorded GPU proposal, NOT a CPU accepted frame/Host/event cohort.
        sealed class GpuRibbonSubmission : IDisposable
        {
            static readonly GpuRibbonSubmission[] retained=new GpuRibbonSubmission[8];
            internal readonly LibraGpuParticleRuntime runtime;
            // Nominal source identity only, NEVER CPU proof of GPU acceptance.
            internal readonly ulong parentNonce;
            internal LibraGpuParticleResources owner;
            readonly SelectedFrame baseline;
            readonly LibraGpuGenerationEpoch.Ticket scope,input,admission;
            readonly LibraGpuRibbonSettings settings;
            readonly int thread=Thread.CurrentThread.ManagedThreadId;
            int slot=-1;
            internal GpuRibbonSubmission(LibraGpuParticleRuntime runtime,GpuRibbonSubmission previous,
                float delta,uint start,uint count,Vector3 position,bool rejectSealForVerification=false,
                float? preparedTime=null,bool forceTerminal=false)
            {
                this.runtime=runtime;
                try
                {
                    runtime.CheckSelectionThread();
                    baseline=runtime.gpuPresentationRoot; settings=runtime.gpuRibbonSettings;
                    scope=baseline?.scope ?? default;
                    input=runtime.selectionInputs.Capture();
                    admission=runtime.selectionInputs.Capture();
                    if (!CurrentSession() || previous!=null &&
                        (!ReferenceEquals(previous.runtime,runtime) || !previous.IsCurrent))
                        throw new InvalidOperationException("Private GPU presentation source mismatch.");
                    runtime.RequireGpuPresentationRoot();
                    if (start >= (uint)runtime.program.capacity)
                        throw new ArgumentOutOfRangeException(nameof(start), "Private Ribbon start must identify a slot, including for zero births.");
                    for (int i=0;i<retained.Length;++i)
                        if (retained[i]==null) { slot=i; retained[i]=this; break; }
                    if (slot<0) throw new NotSupportedException("Private GPU presentation budget exhausted.");
                    var source=previous?.owner ?? runtime.selectedFrame.owner;
                    parentNonce=source.receipt?.nonce ?? 0;
                    if (!ReferenceEquals(source.scopeEpoch,runtime.resources.scopeEpoch))
                        throw new InvalidOperationException("Old GPU scope cannot feed a reset scope.");
                    float previousTime=previous?.owner.recordedTime ?? 0;
                    float time=preparedTime ?? (previousTime+delta);
                    if (float.IsNaN(time) || float.IsInfinity(time) || time<previousTime)
                        throw new ArgumentOutOfRangeException(nameof(delta), "GPU presentation time must remain finite and nondecreasing.");
                    owner=runtime.RecordInactiveFrameFrom(source,delta,start,count,position,time,
                        null,runtime.selectedFrame.cpu.seed,runtime.selectedFrame.cpu.emitter,true,
                        rejectSealForVerification,forceTerminal);
                    if (!CurrentSession())
                        throw new InvalidOperationException("GPU proposal admission changed while recording.");
                    // No AsyncGPUReadback, GetData, CPU topology or Host promotion.
                }
                catch { Dispose(); throw; }
            }
            bool CurrentSession() => runtime.gpuPresentationOnly && baseline!=null &&
                ReferenceEquals(runtime.gpuPresentationRoot,baseline) && !baseline.host.Terminal &&
                ReferenceEquals(runtime.gpuRibbonSettings,settings) && scope.IsCurrent && input.IsCurrent && admission.IsCurrent;
            internal bool IsCurrent => owner!=null && CurrentSession();
            public void Dispose()
            {
                if (thread!=Thread.CurrentThread.ManagedThreadId)
                    throw new InvalidOperationException("Owning engine thread required.");
                owner?.Retire(); owner=null; // Actual draw pins/fenced retirement still own GPU resources.
                if (slot>=0) { retained[slot]=null; slot=-1; }
            }
        }
        void BeginGpuRibbonPresentation()
        {
            if (!IsConfigured) throw new InvalidOperationException("GPU runtime is not configured.");
            BeginGpuRibbonPresentationWithSettings(LibraGpuRibbonSettings.Legacy(program.capacity));
        }
        void BeginGpuRibbonPresentationWithSettings(LibraGpuRibbonSettings settings)
        {
            BeginGpuRibbonPresentationCore(settings,null);
        }
        void BeginGpuRibbonPresentationCore(LibraGpuRibbonSettings settings,LibraGpuVerificationHost rootHost)
        {
            if (!IsConfigured || settings == null || settings.capacity != program.capacity)
                throw new NotSupportedException("Private Unity GPU presentation requires frozen settings and exact slot capacity.");
            RequireGpuPresentationRoot();
            BeginSelectedVerificationCore(false,true,true,rootHost);
            gpuRibbonSettings=settings;
            gpuPresentationRoot=selectedFrame;
            gpuPresentationOnly=true; // CPU root remains unadvanced/unpublished.
        }
        void RequireGpuPresentationRoot()
        {
            if (transform.parent != null || !IsExactIdentity(transform.localToWorldMatrix) ||
                !IsExactIdentity(emitterTransform))
                throw new NotSupportedException("Private GPU Ribbon presentation requires a root with identity transforms.");
        }
        static bool IsExactIdentity(Matrix4x4 matrix)
        {
            for (int row=0; row<4; ++row)
                for (int column=0; column<4; ++column)
                    if (matrix[row,column] != (row==column ? 1f : 0f)) return false;
            return true;
        }
        GpuRibbonSubmission RecordGpuRibbonPresentation(GpuRibbonSubmission previous,float delta,
            uint start,uint count,Vector3 position)
        {
            return new GpuRibbonSubmission(this,previous,delta,start,count,position);
        }
        GpuRibbonSubmission RecordGpuRibbonPresentationRejected(GpuRibbonSubmission previous,float delta,
            uint start,uint count,Vector3 position)
        {
            return new GpuRibbonSubmission(this,previous,delta,start,count,position,true);
        }
        RibbonDraw DrawGpuRibbonPresentation(GpuRibbonSubmission proposal,Matrix4x4 projection)
        {
            if (proposal==null || !ReferenceEquals(proposal.runtime,this) || !proposal.IsCurrent ||
                !gpuPresentationOnly)
                throw new InvalidOperationException("No recorded private GPU presentation.");
            return new RibbonDraw(this,projection,proposal);
        }
#endif
    }
}
