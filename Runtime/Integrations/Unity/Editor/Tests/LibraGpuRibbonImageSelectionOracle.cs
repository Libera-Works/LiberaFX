using System;
using System.Collections;
using System.Collections.Generic;
using System.Reflection;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    // NOT automatic. Caller supplies isolated fresh moving finite-life Emitter
    // fixture and matching native verification ABI. Invoke all 12 combinations.
    // Production entry points never receive any of the readback results here.
    public static class LibraGpuRibbonImageSelectionOracle
    {
        const BindingFlags Private=BindingFlags.Instance|BindingFlags.NonPublic;
        static object Call(object owner,string name,params object[] args) =>
            owner.GetType().GetMethod(name,Private).Invoke(owner,args);
        static object Field(object owner,string name) => owner.GetType().GetField(name,Private).GetValue(owner);
        static object Make(Type type,params object[] args) => Activator.CreateInstance(type,Private,null,args,null);
        static void Require(bool value,string message) { if (!value) throw new InvalidOperationException(message); }
        static IEnumerator Wait(object image)
        {
            float deadline=Time.realtimeSinceStartup+30;
            while (!(bool)Call(image,"Complete"))
            {
                if (Time.realtimeSinceStartup>deadline) throw new TimeoutException("GPU image fence unresolved; no Host commit is inferred.");
                yield return null;
            }
        }
        static IEnumerator WaitReleased(object image)
        {
            float deadline=Time.realtimeSinceStartup+30;
            while (!(bool)Field(image,"released"))
            {
                if (Time.realtimeSinceStartup>deadline) throw new TimeoutException("Completed predecessor image was not retired.");
                yield return null;
            }
        }
        static uint[] Words(object owner,string name)
        {
            var buffer=(ComputeBuffer)Field(owner,name);
            var result=new uint[buffer.count]; buffer.GetData(result); return result;
        }
        static AsyncGPUReadbackRequest ReadImage(object image)
        {
            // Diagnostic readback is an ADDITIONAL consumer after composition.
            // A cancelled coroutine must not free its target while copying.
            Call(image,"AcquireReader");
            try
            {
                return AsyncGPUReadback.Request((RenderTexture)Field(image,"target"),
                    request=>Call(image,"DropReader"));
            }
            catch
            {
                // Ambiguous readback submission: leave the bounded read pin
                // held rather than guessing that no GPU copy was recorded.
                throw;
            }
        }
        static bool Equal(byte[] a,byte[] b)
        {
            if (a.Length!=b.Length) return false;
            for (int i=0;i<a.Length;++i) if (a[i]!=b[i]) return false;
            return true;
        }
        static bool Lit(byte[] bytes)
        {
            for (int i=0;i<bytes.Length;i+=4)
                if (bytes[i]>8 || bytes[i+1]>8 || bytes[i+2]>8) return true;
            return false;
        }
        static void SameSelected(uint[] previous,uint[] next)
        {
            Require(next[0]==1 && next[8]==0,"Rejected offer did not prepare a fallback image record.");
            for (int i=1;i<=7;++i) Require(next[i]==previous[i],"Rejected offer advanced GPU selected identity/clock.");
            Require(next[11]==previous[11],"Rejected offer changed frozen policy.");
        }
        static void HostRejects(LibraGpuParticleRuntime runtime,string method,params object[] args)
        {
            try { Call(runtime,method,args); }
            catch (TargetInvocationException error) when (error.InnerException is NotSupportedException) { return; }
            throw new InvalidOperationException("GPU-only presentation admitted a CPU Host/event publication path.");
        }
        public static IEnumerator Verify(LibraGpuParticleRuntime runtime,int planes,bool trail,int feature)
        {
            if (runtime==null || !Application.isPlaying || !SystemInfo.supportsAsyncGPUReadback ||
                runtime.Capacity<2 || runtime.Capacity>64 ||
                (planes!=1 && planes!=2) || feature<0 || feature>2)
                throw new ArgumentException("Fresh identity-root moving finite-lifetime Emitter fixture C2..64 required.");
            var settingsType=runtime.GetType().Assembly.GetType("LiberaFx.Unity.LibraGpuRibbonSettings",true);
            var key=settingsType.GetNestedType("Key",BindingFlags.NonPublic);
            var wave=settingsType.GetNestedType("Wave",BindingFlags.NonPublic);
            Array keys=null;
            if (feature!=0)
            {
                keys=Array.CreateInstance(key,2);
                keys.SetValue(Make(key,0d,1d,0d,0d,1d/3,1d/3,1),0);
                keys.SetValue(Make(key,1d,0d,0d,0d,1d/3,1d/3,1),1);
            }
            var settings=Make(settingsType,runtime.Capacity,planes,trail?8:0,trail?10000d:0d,
                feature==0?0d:2d,keys,feature==2?Make(wave,.5d,1d,1d,0d):null);
            var proposals=new List<IDisposable>();
            var images=new List<IDisposable>();
            object Record(object source,float delta,uint start,uint count,bool rejected=false)
            {
                var result=Call(runtime,rejected?"RecordGpuRibbonPresentationRejected":"RecordGpuRibbonPresentation",
                    source,delta,start,count,Vector3.zero);
                proposals.Add((IDisposable)result); return result;
            }
            var projection=Matrix4x4.zero;
            projection[0,0]=.6f; projection[0,2]=.3f;
            projection[1,1]=.5f; projection[1,2]=.2f;
            projection[2,3]=.5f; projection[3,3]=1;
            object Offer(object previous,object proposal)
            {
                var result=Call(runtime,"OfferGpuRibbonImageSelection",previous,proposal,projection);
                images.Add((IDisposable)result); return result;
            }
            try
            {
                Call(runtime,"BeginGpuRibbonPresentationWithSettings",settings);
                var hostBaseline=Field(runtime,"selectedFrame");
                var cpu=Field(hostBaseline,"cpu");
                object cpuTime=Field(cpu,"time"),cpuFrame=Field(cpu,"frame");
                var root=Call(runtime,"BeginGpuRibbonImageSelection"); images.Add((IDisposable)root);
                var first=Record(null,.125f,0,1);
                var firstImage=Offer(root,first);
                var second=Record(first,.125f,trail?0u:1u,trail?0u:1u);
                var secondImage=Offer(firstImage,second);
                // Caller may drop predecessor handles immediately. Child owns
                // their image reads until its OWN final composition fence.
                ((IDisposable)root).Dispose(); ((IDisposable)firstImage).Dispose();
                foreach (var old in new[] {root,firstImage})
                    if (!(bool)Field(old,"completed") || (int)Field(old,"readers")!=0)
                        Require(!(bool)Field(old,"released"),"In-flight predecessor image was freed.");
                yield return Wait(secondImage);
                var accepted=Words(secondImage,"selection");
                var secondOwner=Field(second,"owner");
                var secondReceipt=Words(Field(secondOwner,"receipt"),"state");
                Require(accepted[0]==1 && accepted[7]==1 && accepted[8]==1 &&
                    accepted[4]==secondReceipt[7] && accepted[5]==secondReceipt[8] &&
                    accepted[3]==Words(Field(secondOwner,"receipt"),"selector")[0] &&
                    BitConverter.ToSingle(BitConverter.GetBytes(accepted[6]),0)==.25f,
                    "GPU image/selector/clock did not adopt the same valid generation.");
                var request=ReadImage(secondImage);
                while (!request.done) yield return null;
                Require(!request.hasError,"Image validation readback failed.");
                var original=request.GetData<byte>().ToArray();
                Require(Lit(original),"Fixture must actually rasterize a visible nonempty ribbon.");

                var failed=Record(second,.125f,0,0,true);
                var failedImage=Offer(secondImage,failed);
                var descendant=Record(failed,.125f,0,0);
                var descendantImage=Offer(failedImage,descendant);
                // Ready but stale candidate must NOT regress the displayed
                // selector/clock, even though its own raster Guard is successful.
                var staleImage=Offer(descendantImage,second);
                yield return Wait(staleImage);
                foreach (var image in new[] {failedImage,descendantImage,staleImage})
                {
                    SameSelected(accepted,Words(image,"selection"));
                    var copy=ReadImage(image);
                    while (!copy.done) yield return null;
                    Require(!copy.hasError && Equal(original,copy.GetData<byte>().ToArray()),
                        "Rejected/descendant/stale image was not an entire previous-image copy.");
                }
                Require(Words(Field(secondOwner,"ribbon"),"guard")[0]==1 &&
                    Words(Field(Field(failed,"owner"),"ribbon"),"guard")[0]!=1,
                    "Fixture must distinguish Ready and failed GPU work, not just fence completion.");
                yield return WaitReleased(root);
                yield return WaitReleased(firstImage);

                // Deterministic RETRY from retained valid source, not a CPU
                // decision based on readback. Its nominal parent matches the
                // GPU-retained selected identity after the failed offer chain.
                var retry=Record(second,.25f,0,0);
                // Finite CPU matrix, but overflowing projected geometry. Four
                // tetrahedral rows ensure a nonzero vertex has a positive dot;
                // adding max-float translation overflows. Guard alone is Ready.
                var invalidProjection=Matrix4x4.zero;
                float m=float.MaxValue;
                invalidProjection.SetRow(0,new Vector4(m,m,m,m));
                invalidProjection.SetRow(1,new Vector4(m,-m,-m,m));
                invalidProjection.SetRow(2,new Vector4(-m,m,-m,m));
                invalidProjection.SetRow(3,new Vector4(-m,-m,m,m));
                var projected=Call(runtime,"OfferGpuRibbonImageSelection",staleImage,retry,invalidProjection);
                images.Add((IDisposable)projected);
                yield return Wait(projected);
                SameSelected(accepted,Words(projected,"selection"));
                Require(Words(Field(Field(retry,"owner"),"ribbon"),"guard")[0]==1,
                    "Projection rejection must test Ready geometry, not an already failed Guard.");
                var projectedPixels=ReadImage(projected);
                while (!projectedPixels.done) yield return null;
                Require(!projectedPixels.hasError && Equal(original,projectedPixels.GetData<byte>().ToArray()),
                    "Invalid projection replaced the old image with partial/empty raster.");
                var retryImage=Offer(projected,retry);
                yield return Wait(retryImage);
                var retried=Words(retryImage,"selection");
                var retryOwner=Field(retry,"owner");
                var retryReceipt=Words(Field(retryOwner,"receipt"),"state");
                Require(retried[0]==1 && retried[8]==1 && retried[4]==retryReceipt[7] &&
                    retried[5]==retryReceipt[8] &&
                    BitConverter.ToSingle(BitConverter.GetBytes(retried[6]),0)==.5f,
                    "GPU fallback failed to admit a valid retry from its actual selected parent.");
                var particles=new LibraGpuParticle[runtime.Capacity];
                ((ComputeBuffer)Field(retryOwner,"particles")).GetData(particles);
                float life=0;
                foreach (var particle in particles) if (particle.alive!=0) life=Mathf.Max(life,particle.velocityLifetime.w);
                Require(life>0 && life<10 && !float.IsNaN(life),"Fixture requires bounded finite particle lifetime.");
                var empty=Record(retry,life+1,0,0);
                var emptyImage=Offer(retryImage,empty);
                yield return Wait(emptyImage);
                var cleared=Words(emptyImage,"selection");
                Require(cleared[0]==1 && cleared[8]==1 && cleared[4]!=retried[4] &&
                    Words(Field(Field(empty,"owner"),"ribbon"),"state")[15]==0,
                    "Valid empty frame was mistaken for a failed frame and kept a ghost ribbon.");
                var blank=ReadImage(emptyImage);
                while (!blank.done) yield return null;
                Require(!blank.hasError && !Lit(blank.GetData<byte>().ToArray()),"Valid dead frame did not clear the old image.");
                Require(ReferenceEquals(hostBaseline,Field(runtime,"selectedFrame")) &&
                    Equals(cpuTime,Field(cpu,"time")) && Equals(cpuFrame,Field(cpu,"frame")),
                    "GPU presentation or fence completion advanced CPU Host clock/frame.");
                HostRejects(runtime,"StageSelectedFrame",.1f,.1f);
                HostRejects(runtime,"TryCommitSelectedFrame",new object[] {null});
                // Input intent replacement invalidates future old-image offers,
                // but never mutates the immutable old GPU image/CPU Host.
                Call(runtime,"SetSelectedVerificationInputs",Vector3.zero,0d,1u);
                bool rejectedScope=false;
                try { Offer(emptyImage,empty); }
                catch (TargetInvocationException error) when (error.InnerException is InvalidOperationException)
                { rejectedScope=true; }
                Require(rejectedScope && ReferenceEquals(hostBaseline,Field(runtime,"selectedFrame")),
                    "Stale image admission crossed an input/scope replacement.");
            }
            finally
            {
                for (int i=images.Count-1;i>=0;--i) images[i].Dispose();
                for (int i=proposals.Count-1;i>=0;--i) proposals[i].Dispose();
            }
        }
    }
}
