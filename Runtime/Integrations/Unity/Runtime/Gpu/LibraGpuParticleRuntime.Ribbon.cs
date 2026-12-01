using System;
using System.Threading;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    public sealed partial class LibraGpuParticleRuntime
    {
#if UNITY_EDITOR || DEVELOPMENT_BUILD
        // Isolated offscreen draw ONLY. No cameras, Mesh CPU upload, borrowed
        // target/material, domain-reload or device-loss completion guarantee.
        sealed class RibbonDraw : IDisposable
        {
            static readonly RibbonDraw[] retained = new RibbonDraw[32];
            internal RenderTexture target;
            SelectedLease lease;
            LibraGpuParticleResources.ConsumerLease directLease;
            Material material;
            CommandBuffer commands;
            GraphicsFence fence;
            int reservation = -1;
            readonly int thread = Thread.CurrentThread.ManagedThreadId;
            bool submitted, uncertain, released, queued;

            internal RibbonDraw(LibraGpuParticleRuntime runtime, Matrix4x4 viewProjection,
                GpuRibbonSubmission proposal=null)
            {
                try
                {
                    for (int i=0;i<retained.Length;++i)
                        if (retained[i] == null) { reservation=i; retained[i]=this; break; }
                    if (reservation < 0) throw new NotSupportedException("Private GPU Ribbon draw retentions exhausted.");
                    // Acquire only after object allocation/reservation; constructor
                    // argument evaluation must not strand an already acquired pin.
                    var owner=proposal?.owner;
                    uint selector;
                    if (proposal==null)
                    {
                        lease=runtime.AcquireSelectedFrame();
                        owner=lease.snapshot.owner;
                        if (!lease.snapshot.gpuRibbon) throw new InvalidOperationException("Not a GPU Ribbon frame.");
                        selector=lease.snapshot.selector;
                    }
                    else
                    {
                        runtime.CheckSelectionThread();
                        if (!proposal.IsCurrent || !ReferenceEquals(proposal.runtime,runtime))
                            throw new InvalidOperationException("GPU Ribbon proposal input/scope admission expired.");
                        directLease=owner.AcquireConsumer(true);
                        selector=owner.receipt.TargetSelector;
                    }
                    for (int r=0;r<4;++r)
                        for (int c=0;c<4;++c)
                            if (float.IsNaN(viewProjection[r,c]) || float.IsInfinity(viewProjection[r,c]))
                                throw new ArgumentException("Finite explicit view projection required.");
                    if (owner.ribbon == null || !CanSubmit())
                        throw new InvalidOperationException("No selected GPU Ribbon admission.");
                    var shader=Resources.Load<Shader>("LibraGpuOrderedRibbonDraw");
                    if (shader == null || !shader.isSupported) throw new NotSupportedException("Private GPU Ribbon draw shader unavailable.");
                    material=new Material(shader);
                    target=new RenderTexture(64,64,0,RenderTextureFormat.ARGB32,RenderTextureReadWrite.Linear);
                    if (!target.Create()) throw new NotSupportedException("Private GPU Ribbon target allocation failed.");
                    var properties=new MaterialPropertyBlock();
                    properties.SetBuffer("_RibbonVertices",owner.ribbon.vertices);
                    properties.SetBuffer("_RibbonState",owner.ribbon.state);
                    properties.SetBuffer("_RibbonGuard",owner.ribbon.guard);
                    properties.SetBuffer("_ParticleReceipt",owner.receipt.state);
                    properties.SetBuffer("_ParticleSelector",owner.receipt.selector);
                    properties.SetInteger("_ExpectedSelector",unchecked((int)selector));
                    properties.SetInteger("_Capacity",owner.particles.count);
                    var settings=owner.ribbon.settings;
                    if (settings.capacity!=owner.particles.count)
                        throw new InvalidOperationException("GPU Ribbon buffer capacity differs from its immutable snapshot.");
                    properties.SetInteger("_Planes",settings.planes);
                    properties.SetInteger("_Profile",settings.hasProfile?1:0);
                    properties.SetInteger("_TrailPoints",settings.trailPoints);
                    properties.SetInteger("_ExpectedScopeLow",unchecked((int)owner.receipt.scope));
                    properties.SetInteger("_ExpectedScopeHigh",unchecked((int)(owner.receipt.scope>>32)));
                    properties.SetInteger("_ExpectedNonceLow",unchecked((int)owner.receipt.nonce));
                    properties.SetInteger("_ExpectedNonceHigh",unchecked((int)(owner.receipt.nonce>>32)));
                    properties.SetMatrix("_ViewProjection",viewProjection);
                    commands=new CommandBuffer {name="Libra private GPU-generated Ribbon"};
                    commands.SetRenderTarget(target);
                    commands.ClearRenderTarget(false,true,Color.clear);
                    if (settings.Indirect)
                        commands.DrawProceduralIndirect(Matrix4x4.identity,material,0,MeshTopology.Triangles,
                            owner.ribbon.drawArgs,0,properties);
                    else
                        commands.DrawProcedural(Matrix4x4.identity,material,0,MeshTopology.Triangles,
                            checked(owner.particles.count*6),1,properties);
                    fence=commands.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation,
                        SynchronisationStageFlags.AllGPUOperations);
                    if (!CanSubmit()) throw new InvalidOperationException("GPU Ribbon admission revoked before submission.");
                    owner.MarkSubmitted();
                    submitted=true; // Execute exceptions are ambiguous, never treated as no submission.
                    Graphics.ExecuteCommandBuffer(commands);
                }
                catch
                {
                    if (submitted) uncertain=true; // Quarantine entire target/material/owner, not only its buffer.
                    else Release();
                    throw;
                }
            }
            bool CanSubmit() => directLease!=null ? directLease.IsCurrent : lease!=null && lease.IsCurrent;
            internal bool Complete()
            {
                if (thread != Thread.CurrentThread.ManagedThreadId) throw new InvalidOperationException("Owning engine thread required.");
                if (released || uncertain || !submitted) return false;
                try { return fence.passed; }
                catch
                {
                    uncertain=true;
                    Debug.LogError("Libra GPU Ribbon completion fence is unavailable. The entire draw/source cohort is retained, not reusable.");
                    return false;
                }
            }
            public void Dispose()
            {
                if (released || queued) return;
                if (thread != Thread.CurrentThread.ManagedThreadId) throw new InvalidOperationException("Owning engine thread required.");
                if (uncertain) return; // Ambiguous Execute retains the complete cohort forever, no guessed fence.
                if (submitted && !Complete())
                {
                    if (uncertain) return;
                    queued=true;
                    LibraGpuRetirement.RetireRecordedFence(Release,fence,()=>uncertain=true);
                    return;
                }
                Release();
            }
            void Release()
            {
                commands?.Release(); commands=null;
                if (target != null) { target.Release(); DestroyOwnedObject(target); target=null; }
                if (material != null) { DestroyOwnedObject(material); material=null; }
                lease?.Dispose(); lease=null;
                directLease?.Dispose(); directLease=null;
                if (reservation >= 0) { retained[reservation]=null; reservation=-1; }
                released=true;
            }
        }
        RibbonDraw DrawSelectedGpuRibbonVerification(Matrix4x4 viewProjection)
        {
            return new RibbonDraw(this,viewProjection);
        }
#endif
    }
}
