using System;
using System.Threading;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    public sealed partial class LibraGpuParticleRuntime
    {
#if UNITY_EDITOR || DEVELOPMENT_BUILD
        // Immutable GPU IMAGE snapshot, not an accepted particle/CPU Host frame.
        // Only exclusive same-graphics-queue consumers implemented here may read
        // it. No external camera/Scene/material/borrowed-target admission.
        sealed class GpuRibbonImage : IDisposable
        {
            static readonly GpuRibbonImage[] retained=new GpuRibbonImage[8];
            internal readonly LibraGpuParticleRuntime runtime;
            internal readonly LibraGpuRibbonSettings settings;
            readonly SelectedFrame baseline;
            readonly SelectedInputs inputs;
            readonly LibraGpuGenerationEpoch.Ticket scope,admission,inputEpoch;
            readonly int thread=Thread.CurrentThread.ManagedThreadId;
            internal RenderTexture target; // Diagnostic readback only, not a public texture lease.
            internal ComputeBuffer selection;
            internal ComputeBuffer controlReceipt;
            GpuRibbonImage previous;
            RibbonDraw candidateDraw;
            CommandBuffer commands;
            GraphicsFence fence;
            int slot=-1,readers;
            bool submitted,uncertain,completed,disposed,released;

            static int Policy(LibraGpuRibbonSettings settings) => settings.capacity|
                ((settings.planes-1)<<9)|((settings.hasProfile?1:0)<<10)|(settings.trailPoints<<11);

            internal GpuRibbonImage(LibraGpuParticleRuntime runtime,GpuRibbonImage previous=null,
                GpuRibbonSubmission proposal=null,Matrix4x4 projection=default,bool control=false,bool terminal=false)
            {
                this.runtime=runtime;
                baseline=runtime.gpuPresentationRoot; inputs=runtime.selectedInputs;
                settings=runtime.gpuRibbonSettings;
                scope=baseline?.scope ?? default;
                admission=runtime.selectionInputs.Capture();
                inputEpoch=runtime.selectionInputs.Capture();
                try
                {
                    runtime.CheckSelectionThread();
                    runtime.RequireGpuPresentationRoot();
                    if (!runtime.gpuPresentationOnly || settings==null || !Current() ||
                        (previous==null)!=(proposal==null) || (terminal && !control))
                        throw new InvalidOperationException("Private GPU image selection requires one current frozen presentation scope.");
                    if (!SystemInfo.supportsComputeShaders || !SystemInfo.supportsGraphicsFence ||
                        !SystemInfo.supportsAsyncCompute ||
                        !SystemInfo.SupportsRandomWriteOnRenderTextureFormat(RenderTextureFormat.ARGB32))
                        throw new NotSupportedException("Exclusive GPU image selection needs UNorm UAV targets and explicit completion fences.");
                    for (int i=0;i<retained.Length;++i)
                        if (retained[i]==null) { slot=i; retained[i]=this; break; }
                    if (slot<0) throw new NotSupportedException("Private GPU image cohort capacity exhausted; pending/unknown fences cannot be reused.");
                    var shader=Resources.Load<ComputeShader>("LibraGpuRibbonImageSelection");
                    if (shader==null || !shader.HasKernel("ChooseCS") || !shader.HasKernel("ComposeCS") ||
                        !shader.HasKernel("ClearCS"))
                        throw new NotSupportedException("Private GPU image selection shader unavailable.");
                    int choose=shader.FindKernel("ChooseCS"),compose=shader.FindKernel("ComposeCS"),
                        clear=shader.FindKernel("ClearCS");
                    shader.GetKernelThreadGroupSizes(choose,out uint x,out uint y,out uint z);
                    shader.GetKernelThreadGroupSizes(compose,out uint cx,out uint cy,out uint cz);
                    shader.GetKernelThreadGroupSizes(clear,out uint tx,out uint ty,out uint tz);
                    if (x!=1 || y!=1 || z!=1 || cx!=8 || cy!=8 || cz!=1 || tx!=8 || ty!=8 || tz!=1)
                        throw new NotSupportedException("Private GPU image kernel group dimensions changed.");
                    if (proposal!=null)
                    {
                        if (!ReferenceEquals(proposal.runtime,runtime) || !proposal.IsCurrent || proposal.owner?.ribbon==null ||
                            !ReferenceEquals(proposal.owner.ribbon.settings,settings) ||
                            !ReferenceEquals(previous.runtime,runtime) || !ReferenceEquals(previous.settings,settings))
                            throw new InvalidOperationException("GPU image proposal/parent scope or frozen settings mismatch.");
                        previous.AcquireReader();
                        this.previous=previous;
                    }
                    int receiptKernel=-1;
                    if (control)
                    {
                        if (proposal==null || !shader.HasKernel("ReceiptCS"))
                            throw new NotSupportedException("Control receipts require a real image proposal and matching shader.");
                        receiptKernel=shader.FindKernel("ReceiptCS");
                        shader.GetKernelThreadGroupSizes(receiptKernel,out uint rx,out uint ry,out uint rz);
                        if (rx!=1 || ry!=1 || rz!=1) throw new NotSupportedException("Control receipt kernel dimensions changed.");
                        controlReceipt=new ComputeBuffer(16,4);
                        controlReceipt.SetData(new uint[16]);
                    }
                    selection=new ComputeBuffer(12,4);
                    var initial=new uint[12];
                    if (proposal==null)
                    {
                        initial[0]=1; initial[3]=2; initial[11]=(uint)Policy(settings);
                        // Canonical transparent root only: hasFrame=0, no accepted
                        // particle scope/nonce, clock0. NOT fabricated GPU success.
                    }
                    selection.SetData(initial);
                    target=new RenderTexture(64,64,0,RenderTextureFormat.ARGB32,RenderTextureReadWrite.Linear)
                        { enableRandomWrite=true, antiAliasing=1, useMipMap=false, autoGenerateMips=false };
                    if (!target.Create()) throw new NotSupportedException("Private GPU image UAV target creation failed.");
                    if (target.format!=RenderTextureFormat.ARGB32 || target.sRGB)
                        throw new NotSupportedException("Private GPU image requires exact linear ARGB32, not a substituted target format.");
                    commands=new CommandBuffer { name="Libra private GPU image selection (NOT Host commit)" };
                    // Compute-only initialization: never bind ResultImage as
                    // an RTV while also writing its UAV. Candidate RibbonDraw
                    // uses its own separate, saved/restored render-target state.
                    commands.SetComputeTextureParam(shader,clear,"ResultImage",target);
                    commands.DispatchCompute(shader,clear,8,8,1);
                    if (proposal!=null)
                    {
                        // Both this draw and the following image commands use
                        // ExecuteCommandBuffer's graphics queue. No async queue.
                        candidateDraw=new RibbonDraw(runtime,projection,proposal);
                        if (candidateDraw.target.format!=RenderTextureFormat.ARGB32 || candidateDraw.target.sRGB)
                            throw new NotSupportedException("Private candidate image requires exact linear ARGB32.");
                        var owner=proposal.owner; var receipt=owner.receipt;
                        commands.SetComputeBufferParam(shader,choose,"PreviousSelection",previous.selection);
                        commands.SetComputeBufferParam(shader,choose,"CandidateState",owner.ribbon.state);
                        commands.SetComputeBufferParam(shader,choose,"CandidateGuard",owner.ribbon.guard);
                        commands.SetComputeBufferParam(shader,choose,"CandidateReceipt",receipt.state);
                        commands.SetComputeBufferParam(shader,choose,"CandidateSelector",receipt.selector);
                        commands.SetComputeBufferParam(shader,choose,"CandidateVertices",owner.ribbon.vertices);
                        commands.SetComputeBufferParam(shader,choose,"NextSelection",selection);
                        commands.SetComputeTextureParam(shader,choose,"PreviousImage",previous.target);
                        commands.SetComputeTextureParam(shader,choose,"CandidateImage",candidateDraw.target);
                        void Set(string name,uint value) => commands.SetComputeIntParam(shader,name,unchecked((int)value));
                        Set("Capacity",(uint)settings.capacity); Set("Planes",(uint)settings.planes);
                        Set("Profile",settings.hasProfile?1u:0u); Set("TrailPoints",(uint)settings.trailPoints);
                        Set("ExpectedScopeLow",(uint)receipt.scope); Set("ExpectedScopeHigh",(uint)(receipt.scope>>32));
                        Set("ExpectedNonceLow",(uint)receipt.nonce); Set("ExpectedNonceHigh",(uint)(receipt.nonce>>32));
                        Set("ExpectedSelector",receipt.TargetSelector); Set("ParentSelector",receipt.sourceSelector);
                        Set("TerminalFrame",terminal?1u:0u);
                        Set("ParentNonceLow",(uint)proposal.parentNonce); Set("ParentNonceHigh",(uint)(proposal.parentNonce>>32));
                        commands.SetComputeFloatParam(shader,"OfferedTime",owner.recordedTime);
                        commands.SetComputeMatrixParam(shader,"ViewProjection",projection);
                        commands.DispatchCompute(shader,choose,1,1,1);
                        commands.SetComputeBufferParam(shader,compose,"Choice",selection);
                        commands.SetComputeTextureParam(shader,compose,"PreviousImage",previous.target);
                        commands.SetComputeTextureParam(shader,compose,"CandidateImage",candidateDraw.target);
                        commands.SetComputeTextureParam(shader,compose,"ResultImage",target);
                        commands.DispatchCompute(shader,compose,8,8,1);
                        if (control)
                        {
                            commands.SetComputeBufferParam(shader,receiptKernel,"Choice",selection);
                            commands.SetComputeBufferParam(shader,receiptKernel,"CandidateReceipt",receipt.state);
                            commands.SetComputeBufferParam(shader,receiptKernel,"ControlReceipt",controlReceipt);
                            commands.DispatchCompute(shader,receiptKernel,1,1,1);
                        }
                    }
                    fence=commands.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation,
                        SynchronisationStageFlags.AllGPUOperations);
                    if (!Current() || (previous!=null && !previous.Current()))
                        throw new InvalidOperationException("Private GPU image admission revoked before submission.");
                    submitted=true;
                    Graphics.ExecuteCommandBuffer(commands);
                    // This fence covers ALSO reads of previous.target and
                    // candidateDraw.target. Their earlier draw fence alone does NOT.
                    LibraGpuRetirement.RetireRecordedFence(OnCompleted,fence,()=>uncertain=true);
                }
                catch
                {
                    if (submitted) uncertain=true; // Static cohort holds ALL dependencies.
                    else
                    {
                        commands?.Release(); commands=null;
                        DropDependencies(); Release();
                    }
                    throw;
                }
            }
            void CheckThread()
            {
                if (thread!=Thread.CurrentThread.ManagedThreadId)
                    throw new InvalidOperationException("Owning engine thread required.");
            }
            bool Current() => runtime.gpuPresentationOnly && !disposed && !released && !uncertain &&
                scope.IsCurrent && admission.IsCurrent && inputEpoch.IsCurrent &&
                ReferenceEquals(runtime.gpuPresentationRoot,baseline) && ReferenceEquals(runtime.selectedInputs,inputs) &&
                ReferenceEquals(runtime.gpuRibbonSettings,settings) && baseline!=null && !baseline.host.Terminal;
            internal void AcquireReader()
            {
                CheckThread();
                if (!Current()) throw new InvalidOperationException("Old/released GPU image cannot feed a new scope.");
                checked { ++readers; }
            }
            internal void DropReader()
            {
                CheckThread();
                if (readers<=0) throw new InvalidOperationException("GPU image reader underflow.");
                --readers; TryRelease();
            }
            void DropDependencies()
            {
                previous?.DropReader(); previous=null;
                candidateDraw?.Dispose(); candidateDraw=null;
            }
            void OnCompleted()
            {
                CheckThread();
                if (uncertain) return;
                try
                {
                    completed=true;
                    commands?.Release(); commands=null;
                    // A copied image no longer depends on the entire history
                    // of old images or particle buffers after this final fence.
                    DropDependencies(); TryRelease();
                }
                catch
                {
                    uncertain=true;
                    Debug.LogError("Libra GPU image dependency retirement failed. Cohort retained; no Host commit.");
                }
            }
            internal bool Complete()
            {
                CheckThread();
                if (uncertain || released || !submitted) return false;
                if (completed) return true;
                try
                {
                    if (!fence.passed) return false;
                }
                catch
                {
                    uncertain=true;
                    Debug.LogError("Libra GPU image fence unavailable. Whole cohort retained; no inferred GPU success.");
                    return false;
                }
                // Polling success says only completion. The recorded-fence
                // callback owns dependency retirement; do not invoke it twice.
                return true;
            }
            public void Dispose()
            {
                CheckThread(); disposed=true; TryRelease();
            }
            void TryRelease()
            {
                if (disposed && completed && readers==0 && !uncertain && !released) Release();
            }
            void Release()
            {
                commands?.Release(); commands=null;
                selection?.Release(); selection=null;
                controlReceipt?.Release(); controlReceipt=null;
                if (target!=null) { target.Release(); DestroyOwnedObject(target); target=null; }
                if (slot>=0) { retained[slot]=null; slot=-1; }
                released=true;
            }
        }
        GpuRibbonImage BeginGpuRibbonImageSelection() => new GpuRibbonImage(this);
        GpuRibbonImage OfferGpuRibbonImageSelection(GpuRibbonImage previous,GpuRibbonSubmission proposal,Matrix4x4 projection)
        {
            if (previous==null || proposal==null)
                throw new ArgumentNullException("GPU image offers require both an immutable prior image and a proposal.");
            return new GpuRibbonImage(this,previous,proposal,projection);
        }
#endif
    }
}
