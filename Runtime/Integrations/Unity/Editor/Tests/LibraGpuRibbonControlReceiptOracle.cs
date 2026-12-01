using System;
using System.Collections;
using System.Collections.Generic;
using System.Reflection;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // Explicit isolated fresh Emitter fixture only. No automatic launch/build.
    // Control traffic is 64B. No particle, vertex or image download, even here.
    // Resource identity/clock checks do NOT establish observed pixels.
    public static class LibraGpuRibbonControlReceiptOracle
    {
        const BindingFlags Private=BindingFlags.Instance|BindingFlags.NonPublic;
        static object Call(object owner,string name,params object[] args) =>
            owner.GetType().GetMethod(name,Private).Invoke(owner,args);
        static object Field(object owner,string name) => owner.GetType().GetField(name,Private|BindingFlags.Public).GetValue(owner);
        static bool Property(object owner,string name) => (bool)owner.GetType().GetProperty(name,Private).GetValue(owner);
        static void Require(bool value,string message) { if (!value) throw new InvalidOperationException(message); }
        static object Settings(LibraGpuParticleRuntime runtime,int planes,bool trail,int feature)
        {
            var type=runtime.GetType().Assembly.GetType("LiberaFx.Unity.LibraGpuRibbonSettings",true);
            object Make(Type t,params object[] values) => Activator.CreateInstance(t,Private,null,values,null);
            Array keys=null;
            if (feature!=0)
            {
                var key=type.GetNestedType("Key",BindingFlags.NonPublic);
                keys=Array.CreateInstance(key,2);
                keys.SetValue(Make(key,0d,1d,0d,0d,1d/3,1d/3,1),0);
                keys.SetValue(Make(key,1d,0d,0d,0d,1d/3,1d/3,1),1);
            }
            return Make(type,runtime.Capacity,planes,trail?8:0,trail?10000d:0d,feature==0?0d:2d,keys,
                feature==2?Make(type.GetNestedType("Wave",BindingFlags.NonPublic),.5d,1d,1d,0d):null);
        }
        static Matrix4x4 Projection()
        {
            var m=Matrix4x4.zero;
            m[0,0]=.6f; m[0,2]=.3f; m[1,1]=.5f; m[1,2]=.2f; m[2,3]=.5f; m[3,3]=1;
            return m;
        }
        static IEnumerator Ready(LibraGpuParticleRuntime runtime,object pending,int expected)
        {
            float deadline=Time.realtimeSinceStartup+8;
            while (true)
            {
                int status=(int)Call(runtime,"TryCommitGpuRibbonControlClock",pending);
                if (status!=0) { Require(status==expected,"Unexpected control publication result."); yield break; }
                if (Time.realtimeSinceStartup>deadline) throw new TimeoutException("Control receipt remained pending.");
                yield return null;
            }
        }
        static IEnumerator Notification(object pending)
        {
            float deadline=Time.realtimeSinceStartup+8;
            while (!Property(pending,"NotificationCompleted"))
            {
                if (Time.realtimeSinceStartup>deadline) throw new TimeoutException("Control callback did not arrive.");
                yield return null;
            }
        }
        public static IEnumerator Verify(LibraGpuParticleRuntime runtime,int planes,bool trail,int feature)
        {
            if (runtime==null || !Application.isPlaying || runtime.Capacity<2 || runtime.Capacity>64 ||
                (planes!=1 && planes!=2) || feature<0 || feature>2)
                throw new ArgumentException("Fresh identity-root moving Emitter C2..64 required.");
            var pending=new List<IDisposable>();
            object Stage(float delta,uint count,bool rejected=false)
            {
                var p=Call(runtime,rejected?"StageRejectedGpuRibbonControlClock":"StageGpuRibbonControlClock",
                    delta,count,Vector3.zero,Projection());
                pending.Add((IDisposable)p); return p;
            }
            IDisposable held=null;
            try
            {
                Call(runtime,"BeginGpuRibbonControlClock",Settings(runtime,planes,trail,feature),5f);
                var baseline=Field(runtime,"selectedFrame");
                var first=Stage(.125f,1);
                Require(ReferenceEquals(baseline,Field(runtime,"selectedFrame")),"Submission/callback published before main-thread gate.");
                yield return Notification(first);
                Require(ReferenceEquals(baseline,Field(runtime,"selectedFrame")),
                    "Completed callback alone published clock/image.");
                yield return Ready(runtime,first,1);
                var current=Field(runtime,"selectedFrame");
                Require((double)Field(Field(Field(current,"host"),"snapshot"),"effectTime")==.125 &&
                    (float)Field(Field(current,"cpu"),"time")==.125f &&
                    ((uint[])Field(first,"words")).Length==16 &&
                    (uint)Field(Field(Field(current,"host"),"snapshot"),"pendingEvents")==0,
                    "Native clock/CPU/control receipt mismatch.");
                var visible=Stage(.125f,trail?0u:1u);
                yield return Ready(runtime,visible,1);
                current=Field(runtime,"selectedFrame");
                held=(IDisposable)Call(runtime,"AcquireGpuRibbonControlFrame");
                Require(ReferenceEquals(Field(held,"snapshot"),current),"Lease split Host/image generations.");
                var image=Field(current,"controlImage");
                var target=Field(image,"target");
                var failed=Stage(.125f,0,true);
                yield return Ready(runtime,failed,2);
                Require(ReferenceEquals(current,Field(runtime,"selectedFrame")) &&
                    (float)Field(Field(current,"cpu"),"time")==.25f,
                    "Rejected receipt published CPU clock or image.");
                Require(ReferenceEquals(image,Field(Field(runtime,"selectedFrame"),"controlImage")) &&
                    ReferenceEquals(target,Field(image,"target")),"Rejected frame replaced the published image.");
                var older=Stage(.125f,0);
                var newer=Stage(.25f,0);
                bool backpressure=false;
                try { Stage(.125f,0); }
                catch (TargetInvocationException e) when (e.InnerException is NotSupportedException &&
                    e.InnerException.Message.StartsWith("Two control receipts already pending",StringComparison.Ordinal))
                { backpressure=true; }
                Require(backpressure,"Third pending attempt bypassed bounded backpressure.");
                // Poll/publish in reverse order irrespective of callback order.
                yield return Ready(runtime,newer,1);
                Require((float)Field(Field(Field(runtime,"selectedFrame"),"cpu"),"time")==.5f,
                    "Newer sibling clock mismatch.");
                yield return Ready(runtime,older,2);
                yield return Notification(older);
                Require((int)Call(runtime,"TryCommitGpuRibbonControlClock",older)==2 &&
                    !Property(held,"IsCurrent"),"Stale callback/lease regained admission.");
                var published=Field(runtime,"selectedFrame");
                var stopped=Stage(.125f,0);
                runtime.StopSimulation();
                yield return Ready(runtime,stopped,2);
                yield return Notification(stopped);
                Require((int)Call(runtime,"TryCommitGpuRibbonControlClock",stopped)==2,
                    "Completed stopped callback regained publication admission.");
                Require(ReferenceEquals(published,Field(runtime,"selectedFrame")),"Late stopped receipt replaced the last committed cohort.");
                runtime.ResetSimulation();
                yield return Ready(runtime,stopped,2);
                Require(Field(runtime,"selectedFrame")==null,"Late callback resurrected a reset scope.");
            }
            finally
            {
                held?.Dispose();
                foreach (var p in pending) p.Dispose();
            }
        }
        // Separate fresh fixture: a ready response left uncommitted beyond the
        // explicit deadline MUST NOT publish later. No main-thread GPU wait.
        public static IEnumerator VerifyDeadline(LibraGpuParticleRuntime runtime)
        {
            Call(runtime,"BeginGpuRibbonControlClock",Settings(runtime,1,false,0),.1f);
            var baseline=Field(runtime,"selectedFrame");
            object pending=null;
            try
            {
                try { pending=Call(runtime,"StageGpuRibbonControlClock",.01f,0u,Vector3.zero,Projection()); }
                catch (TargetInvocationException e) when (e.InnerException is TimeoutException) { }
                yield return new WaitForSecondsRealtime(.2f);
                if (pending!=null)
                    Require((int)Call(runtime,"TryCommitGpuRibbonControlClock",pending)==2,"Expired success was published late.");
                Require(ReferenceEquals(baseline,Field(runtime,"selectedFrame")),"Timeout changed CPU Host or image.");
            }
            finally { (pending as IDisposable)?.Dispose(); }
        }
        // Separate fresh fixture: a legitimate zero-birth/zero-delta empty GPU
        // frame must publish a NEW image cohort, not be mistaken for failure.
        public static IEnumerator VerifyEmpty(LibraGpuParticleRuntime runtime)
        {
            Call(runtime,"BeginGpuRibbonControlClock",Settings(runtime,1,false,0),5f);
            var baseline=Field(runtime,"selectedFrame");
            var pending=Call(runtime,"StageGpuRibbonControlClock",0f,0u,Vector3.zero,Projection());
            try
            {
                yield return Ready(runtime,pending,1);
                var current=Field(runtime,"selectedFrame");
                var packet=(uint[])Field(pending,"words");
                Require(!ReferenceEquals(current,baseline) && packet[1]==1 && packet[5]==0 &&
                    packet[6]==0 && packet[7]==0 && packet[12]==0 &&
                    !ReferenceEquals(Field(current,"controlImage"),Field(baseline,"controlImage")) &&
                    (double)Field(Field(Field(current,"host"),"snapshot"),"effectTime")==0,
                    "Valid empty frame was rejected or mixed with an old image.");
            }
            finally { ((IDisposable)pending).Dispose(); }
        }
        // Separate fresh fixture: replace explicit inputs after submission.
        // Neither the acknowledgement nor its late arrival can adopt that frame.
        public static IEnumerator VerifyInputInvalidation(LibraGpuParticleRuntime runtime)
        {
            Call(runtime,"BeginGpuRibbonControlClock",Settings(runtime,1,false,0),5f);
            var baseline=Field(runtime,"selectedFrame");
            var pending=Call(runtime,"StageGpuRibbonControlClock",.125f,0u,Vector3.zero,Projection());
            try
            {
                Call(runtime,"SetSelectedVerificationInputs",Vector3.zero,0d,1u);
                Require((int)Call(runtime,"TryCommitGpuRibbonControlClock",pending)==2,"Invalidated inputs were committed.");
                yield return Notification(pending);
                Require((int)Call(runtime,"TryCommitGpuRibbonControlClock",pending)==2 &&
                    ReferenceEquals(baseline,Field(runtime,"selectedFrame")),"Late invalidated callback published a frame.");
            }
            finally { ((IDisposable)pending).Dispose(); }
        }
        public static IEnumerator VerifyDiscard(LibraGpuParticleRuntime runtime)
        {
            Call(runtime,"BeginGpuRibbonControlClock",Settings(runtime,1,false,0),5f);
            var baseline=Field(runtime,"selectedFrame");
            var pending=Call(runtime,"StageGpuRibbonControlClock",.125f,0u,Vector3.zero,Projection());
            try
            {
                ((IDisposable)pending).Dispose();
                if (!Property(pending,"NotificationCompleted"))
                    Require((int)Field(pending,"slot")>=0 && Field(pending,"image")!=null,
                        "Discard returned its physical readback cohort before callback completion.");
                yield return Notification(pending);
                Require((int)Call(runtime,"TryCommitGpuRibbonControlClock",pending)==2 &&
                    ReferenceEquals(baseline,Field(runtime,"selectedFrame")),"Discarded receipt published later.");
            }
            finally { ((IDisposable)pending).Dispose(); }
        }
        public static IEnumerator VerifyReset(LibraGpuParticleRuntime runtime)
        {
            Call(runtime,"BeginGpuRibbonControlClock",Settings(runtime,1,false,0),5f);
            var pending=Call(runtime,"StageGpuRibbonControlClock",.125f,0u,Vector3.zero,Projection());
            try
            {
                runtime.ResetSimulation();
                if (!Property(pending,"NotificationCompleted"))
                    Require((int)Field(pending,"slot")>=0 && Field(pending,"image")!=null,
                        "Reset recycled an outstanding readback cohort.");
                yield return Notification(pending);
                Require((int)Call(runtime,"TryCommitGpuRibbonControlClock",pending)==2 &&
                    Field(runtime,"selectedFrame")==null,"Completed pre-reset packet resurrected its scope.");
            }
            finally { ((IDisposable)pending).Dispose(); }
        }
        static string Claim(LibraGpuParticleRuntime runtime,out object cursor,out object data)
        {
            object[] args={null,null};
            var result=Call(runtime,"ClaimSelectedVerificationEvent",args).ToString();
            cursor=args[0]; data=args[1]; return result;
        }
        static string Ack(LibraGpuParticleRuntime runtime,object cursor)
        {
            object[] args={cursor};
            return Call(runtime,"AcknowledgeSelectedVerificationEvent",args).ToString();
        }
        // Explicit caller-owned isolated fixture + authored ROOT LFXB (not LFXP).
        // No fallback, auto import, application callback or payload readback.
        public static IEnumerator VerifyAuthoredRoot(LibraGpuParticleRuntime runtime,byte[] rootBytecode,
            int planes=2,bool trail=true,int feature=2)
        {
            var input=(byte[])rootBytecode.Clone();
            Call(runtime,"BeginGpuRibbonControlRoot",Settings(runtime,planes,trail,feature),5f,input);
            Array.Clear(input,0,input.Length); // Owned Host must not borrow this.
            var attempts=new List<IDisposable>();
            object Stage(string name,params object[] args)
            {
                var p=Call(runtime,name,args); attempts.Add((IDisposable)p); return p;
            }
            IDisposable lease=null;
            try
            {
                var initial=Field(runtime,"selectedFrame");
                var first=Stage("StageGpuRibbonControlClock",.125f,1u,Vector3.zero,Projection());
                yield return Notification(first);
                Require(ReferenceEquals(initial,Field(runtime,"selectedFrame")) &&
                    Claim(runtime,out _,out _)=="NotReady","Candidate escaped before its receipt gate.");
                yield return Ready(runtime,first,1);
                var current=Field(runtime,"selectedFrame");
                Require(Property(Field(current,"host"),"RootControl"),"Fixture fallback replaced authored root.");
                var failed=Stage("StageRejectedGpuRibbonControlRootTermination",Projection());
                yield return Ready(runtime,failed,2);
                Require(ReferenceEquals(current,Field(runtime,"selectedFrame")) &&
                    Claim(runtime,out _,out _)=="NotReady","Failed GPU termination leaked its real Host event.");
                var fork=Stage("StageGpuRibbonControlClock",.125f,0u,Vector3.zero,Projection());
                var stop=Stage("StageGpuRibbonControlRootTermination",Projection());
                yield return Notification(stop);
                Require(ReferenceEquals(current,Field(runtime,"selectedFrame")) &&
                    Claim(runtime,out _,out _)=="NotReady","Terminal callback published before selection.");
                yield return Ready(runtime,stop,1);
                yield return Ready(runtime,fork,2);
                var terminal=Field(runtime,"selectedFrame");
                var packet=(uint[])Field(stop,"words");
                Require(!ReferenceEquals(current,terminal) && Property(Field(terminal,"host"),"Terminal") &&
                    (float)Field(Field(terminal,"cpu"),"time")==.125f && packet[7]==0 &&
                    (packet[13]&(1u<<15))!=0,"Terminal image/clock/clear attestation split.");
                lease=(IDisposable)Call(runtime,"AcquireGpuRibbonControlFrame");
                Require(Property(lease,"IsCurrent") && ReferenceEquals(Field(lease,"snapshot"),terminal),
                    "Terminal clear image cannot be leased with its selected Host.");
                Require(Claim(runtime,out var cursor,out var data)=="Ok" &&
                    (uint)Field(data,"Kind")==5 && (ulong)Field(data,"InstanceId")==0 &&
                    (double)Field(data,"Time")==.125 && (ulong)Field(cursor,"sequence")==1,
                    "Expected the actual root ForceTerminated batch.");
                Require(Claim(runtime,out _,out _)=="Busy" && Ack(runtime,cursor)=="Ok" &&
                    Ack(runtime,cursor)=="Ok" && Claim(runtime,out _,out _)=="NotReady" &&
                    (int)Call(runtime,"TryCommitGpuRibbonControlClock",stop)==2,
                    "Terminal event was replayed or a consumed attempt recommitted.");
                runtime.ResetSimulation();
                Require(Ack(runtime,cursor)=="NotReady","Reset resurrected a terminal cursor.");
            }
            finally
            {
                lease?.Dispose();
                foreach (var p in attempts) p.Dispose();
            }
        }
        public static IEnumerator VerifyAuthoredRootReset(LibraGpuParticleRuntime runtime,byte[] rootBytecode)
        {
            Call(runtime,"BeginGpuRibbonControlRoot",Settings(runtime,1,false,0),5f,rootBytecode);
            var pending=Call(runtime,"StageGpuRibbonControlRootTermination",Projection());
            try
            {
                runtime.ResetSimulation();
                yield return Notification(pending);
                Require((int)Call(runtime,"TryCommitGpuRibbonControlClock",pending)==2 &&
                    Field(runtime,"selectedFrame")==null && Claim(runtime,out _,out _)=="NotReady",
                    "Reset published an obsolete root terminal image/event batch.");
            }
            finally { ((IDisposable)pending).Dispose(); }
        }
    }
}
