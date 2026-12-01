using System;
using System.Collections;
using System.Reflection;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    // Explicit caller-owned fresh PlayMode Emitter fixture only; no automatic
    // launch/build/settings mutation. ALL readbacks below are diagnostic only.
    // Invoke for Chain/Trail x 1/2 planes x feature0/plain,1/profile,2/wave.
    public static class LibraGpuRibbonAdvancedOracle
    {
        const BindingFlags Private=BindingFlags.Instance|BindingFlags.NonPublic;
        static object Call(object owner,string name,params object[] args) =>
            owner.GetType().GetMethod(name,Private).Invoke(owner,args);
        static object Field(object owner,string name) => owner.GetType().GetField(name,Private).GetValue(owner);
        static object Make(Type type,params object[] args) => Activator.CreateInstance(type,Private,null,args,null);
        static void Require(bool value,string message) { if (!value) throw new InvalidOperationException(message); }
        static void Reject(Action action)
        {
            try { action(); }
            catch (TargetInvocationException error) when (error.InnerException is ArgumentException ||
                error.InnerException is InvalidOperationException || error.InnerException is NotSupportedException) { return; }
            throw new InvalidOperationException("Invalid GPU proposal was admitted.");
        }
        static IEnumerator Wait(object draw)
        {
            float deadline=Time.realtimeSinceStartup+30;
            while (!(bool)Call(draw,"Complete"))
            {
                if (Time.realtimeSinceStartup>deadline) throw new TimeoutException("GPU Ribbon consumer fence unresolved.");
                yield return null;
            }
        }
        static uint[] Words(object owner,string name)
        {
            var buffer=(ComputeBuffer)Field(owner,name);
            var words=new uint[buffer.count]; buffer.GetData(words); return words;
        }
        [StructLayout(LayoutKind.Sequential)]
        struct TrailMeta { internal uint low,high,count,reserved; }
        static TrailMeta[] History(object ribbon)
        {
            var buffer=(ComputeBuffer)Field(ribbon,"trailMeta");
            var meta=new TrailMeta[buffer.count]; buffer.GetData(meta); return meta;
        }
        static bool Lit(byte[] bytes)
        {
            for (int i=0;i<bytes.Length;i+=4)
                if (bytes[i]>8 || bytes[i+1]>8 || bytes[i+2]>8) return true;
            return false;
        }
        static bool Equal(byte[] a,byte[] b)
        {
            if (a.Length!=b.Length) return false;
            for (int i=0;i<a.Length;++i) if (a[i]!=b[i]) return false;
            return true;
        }
        public static IEnumerator Verify(LibraGpuParticleRuntime runtime,int planes,bool trail,int feature)
        {
            if (runtime==null || !Application.isPlaying || runtime.Capacity<2 || runtime.Capacity>64 ||
                (planes!=1 && planes!=2) || feature<0 || feature>2)
                throw new ArgumentException("Fresh root/identity finite-lifetime moving Emitter fixture C2..64 required.");
            var type=runtime.GetType().Assembly.GetType("LiberaFx.Unity.LibraGpuRibbonSettings",true);
            var key=type.GetNestedType("Key",BindingFlags.NonPublic);
            var wave=type.GetNestedType("Wave",BindingFlags.NonPublic);
            Array keys=null;
            if (feature!=0)
            {
                keys=Array.CreateInstance(key,2);
                keys.SetValue(Make(key,0d,1d,0d,0d,1d/3,1d/3,1),0);
                keys.SetValue(Make(key,1d,0d,0d,0d,1d/3,1d/3,1),1);
            }
            var settings=Make(type,runtime.Capacity,planes,trail?8:0,trail?10000d:0d,
                feature!=0?2d:0d,keys,feature==2?Make(wave,.5d,1d,1d,0d):null);
            object first=null,second=null,dead=null,reborn=null,failed=null,descendant=null,stillborn=null,afterStillborn=null;
            IDisposable draw=null,badDraw=null,rebornDraw=null,stillbornDraw=null;
            try
            {
                Call(runtime,"BeginGpuRibbonPresentationWithSettings",settings);
                var baseline=Field(runtime,"selectedFrame");
                first=Call(runtime,"RecordGpuRibbonPresentation",null,.125f,0u,1u,Vector3.zero);
                second=Call(runtime,"RecordGpuRibbonPresentation",first,.125f,trail?0u:1u,
                    trail?0u:1u,new Vector3(.25f,0,0));
                var projection=Matrix4x4.zero;
                projection[0,0]=.6f; projection[0,2]=.3f;
                projection[1,1]=.5f; projection[1,2]=.2f;
                projection[2,3]=.5f; projection[3,3]=1;
                draw=(IDisposable)Call(runtime,"DrawGpuRibbonPresentation",second,projection);
                yield return Wait(draw);
                var owner=Field(second,"owner"); var ribbon=Field(owner,"ribbon");
                Reject(()=>Call(runtime,"RecordGpuRibbonPresentation",second,float.NaN,0u,0u,Vector3.zero));
                Reject(()=>Call(runtime,"RecordGpuRibbonPresentation",second,-.01f,0u,0u,Vector3.zero));
                Reject(()=>Call(runtime,"RecordGpuRibbonPresentation",second,0f,(uint)runtime.Capacity,0u,Vector3.zero));
                Reject(()=>Call(runtime,"RecordGpuRibbonPresentation",second,0f,0u,(uint)runtime.Capacity+1,Vector3.zero));
                var state=Words(ribbon,"state"); var guard=Words(ribbon,"guard");
                Require(state[0]==1 && state[14]==1 && state[15]==6*planes*(feature!=0?16:1) &&
                    state[16]==(trail?2:1) && state[18]==planes-1 &&
                    state[19]==((feature!=0?1:0)|((trail?8:0)<<8)) && guard[0]==1,
                    "Real GPU geometry/policy/Guard mismatch.");
                if (trail || planes==2 || feature!=0)
                {
                    var args=Words(ribbon,"drawArgs");
                    Require(guard.Length==12 && args.Length==4 && args[0]==state[15] && args[1]==1 &&
                        args[2]==0 && args[3]==0 && guard[8]==args[0],"Typed indirect arguments mismatch.");
                }
                var particles=new LibraGpuParticle[runtime.Capacity];
                ((ComputeBuffer)Field(owner,"particles")).GetData(particles);
                var vertices=new Vector4[checked((int)state[15]*3)];
                ((ComputeBuffer)Field(ribbon,"vertices")).GetData(vertices,0,0,vertices.Length);
                Vector3 start=particles[0].positionAge,end=particles[1].positionAge;
                Vector4 startColor=particles[0].color,endColor=particles[1].color;
                float rawWidth=particles[0].sizeRotation.x;
                if (trail)
                {
                    var original=new LibraGpuParticle[runtime.Capacity];
                    ((ComputeBuffer)Field(Field(first,"owner"),"particles")).GetData(original);
                    start=original[0].positionAge; end=particles[0].positionAge;
                    startColor=original[0].color; endColor=particles[0].color;
                    rawWidth=original[0].sizeRotation.x;
                    var meta=History(ribbon);
                    Require(meta[0].low==1 && meta[0].high==0 && meta[0].count==1 &&
                        meta[0].reserved==0,"Actual saved anchor must stay below minDistance.");
                }
                Require((end-start).sqrMagnitude>1e-10,"Fixture did not actually move/separate particles.");
                int lastSegment=(feature!=0?15:0)*6*planes;
                Require((((Vector3)vertices[0]+(Vector3)vertices[3])*.5f-start).sqrMagnitude<1e-8f &&
                    (((Vector3)vertices[(lastSegment+2)*3]+(Vector3)vertices[(lastSegment+5)*3])*.5f-end).sqrMagnitude<1e-8f,
                    "Actual GPU path endpoints mismatch.");
                Require((vertices[1]-startColor).sqrMagnitude<1e-8f &&
                    (vertices[(lastSegment+5)*3+1]-endColor).sqrMagnitude<1e-8f &&
                    Mathf.Abs(vertices[0].w)<1e-6f &&
                    Mathf.Abs(vertices[(lastSegment+5)*3].w-1)<1e-6f,
                    "Captured RGBA or arc-length UV endpoints mismatch.");
                float expectedWidth=rawWidth*(feature==0?1:feature==1?2:1); // t=.25, A=.5, phase0 => factor .5.
                Require(Mathf.Abs(Vector3.Distance(vertices[0],vertices[3])-expectedWidth)<1e-4f,
                    "Profile/wave start width mismatch.");
                if (planes==2)
                {
                    Vector3 primary=(Vector3)(vertices[3]-vertices[0]);
                    Vector3 secondary=(Vector3)(vertices[21]-vertices[18]);
                    Require(Mathf.Abs(Vector3.Dot(primary.normalized,secondary.normalized))<1e-4f &&
                        Mathf.Abs(secondary.magnitude-primary.magnitude)<1e-4f,"Cross orientation mismatch.");
                }
                var request=AsyncGPUReadback.Request((RenderTexture)Field(draw,"target"));
                while (!request.done) yield return null;
                Require(!request.hasError,"Validation pixels unavailable.");
                var image=request.GetData<byte>().ToArray();
                Require(Lit(image),"Real exclusive GPU raster produced no visible pixels.");
                failed=Call(runtime,"RecordGpuRibbonPresentationRejected",second,.125f,0u,0u,Vector3.zero);
                descendant=Call(runtime,"RecordGpuRibbonPresentation",failed,.125f,0u,0u,Vector3.zero);
                badDraw=(IDisposable)Call(runtime,"DrawGpuRibbonPresentation",descendant,projection);
                yield return Wait(badDraw);
                var badRibbon=Field(Field(descendant,"owner"),"ribbon");
                Require(Words(badRibbon,"state")[0]!=1 && Words(badRibbon,"guard")[0]!=1,
                    "Failed ancestor was published by descendant.");
                if (trail || planes==2 || feature!=0)
                    Require(Words(badRibbon,"drawArgs")[0]==0,"Failed generation exposed indirect vertices.");
                var rejected=AsyncGPUReadback.Request((RenderTexture)Field(badDraw,"target"));
                while (!rejected.done) yield return null;
                Require(!rejected.hasError && !Lit(rejected.GetData<byte>().ToArray()),
                    "Rejected descendant raster exposed partial geometry.");
                var unchanged=AsyncGPUReadback.Request((RenderTexture)Field(draw,"target"));
                while (!unchanged.done) yield return null;
                Require(!unchanged.hasError && Equal(image,unchanged.GetData<byte>().ToArray()) &&
                    ReferenceEquals(baseline,Field(runtime,"selectedFrame")),
                    "Unpublished failure changed prior target or CPU selected Host.");
                float life=0;
                foreach (var particle in particles)
                    if (particle.alive!=0) life=Mathf.Max(life,particle.velocityLifetime.w);
                Require(life>0 && life<10 && !float.IsNaN(life),"Fixture requires bounded finite lifetime.");
                dead=Call(runtime,"RecordGpuRibbonPresentation",second,life+1,0u,0u,Vector3.zero);
                reborn=Call(runtime,"RecordGpuRibbonPresentation",dead,0f,0u,1u,Vector3.zero);
                rebornDraw=(IDisposable)Call(runtime,"DrawGpuRibbonPresentation",reborn,projection);
                yield return Wait(rebornDraw);
                var freshOwner=Field(reborn,"owner"); var fresh=Field(freshOwner,"ribbon");
                var freshState=Words(fresh,"state");
                Require(freshState[0]==1 && freshState[14]==0 && freshState[15]==0 &&
                    freshState[12]==(trail?2u:3u),"Death/rebirth reused a stable ID or inherited an old edge.");
                if (trail)
                {
                    var deadRibbon=Field(Field(dead,"owner"),"ribbon");
                    var cleared=History(deadRibbon);
                    for (int i=0;i<runtime.Capacity;++i)
                        Require(cleared[i].low==0 && cleared[i].high==0 && cleared[i].count==0 &&
                            cleared[i].reserved==0,"Death failed to clear history identity.");
                    var samplesBuffer=(ComputeBuffer)Field(deadRibbon,"trailSamples");
                    var samples=new Vector4[samplesBuffer.count]; samplesBuffer.GetData(samples);
                    foreach (var sample in samples) Require(sample==Vector4.zero,"Dead history retained stale sample bytes.");
                    Require(History(fresh)[0].count==1 && History(fresh)[0].low==2,
                        "Rebirth failed to start fresh.");
                }
                stillborn=Call(runtime,"RecordGpuRibbonPresentation",reborn,life+1,1u,1u,Vector3.zero);
                afterStillborn=Call(runtime,"RecordGpuRibbonPresentation",stillborn,0f,0u,1u,Vector3.zero);
                stillbornDraw=(IDisposable)Call(runtime,"DrawGpuRibbonPresentation",afterStillborn,projection);
                yield return Wait(stillbornDraw);
                var stillState=Words(Field(Field(stillborn,"owner"),"ribbon"),"state");
                var afterState=Words(Field(Field(afterStillborn,"owner"),"ribbon"),"state");
                Require(stillState[0]==1 && stillState[12]==(trail?3u:4u) && stillState[14]==0 &&
                    afterState[0]==1 && afterState[12]==(trail?4u:5u) && afterState[14]==0,
                    "Actual stillborn birth lost identity or reconnected an old edge.");
                // Free HANDLE slots without yielding; physical buffers still
                // require their existing strict fence. Descendant remains pinned
                // by badDraw even though its handle is disposed.
                ((IDisposable)descendant).Dispose(); descendant=null;
                ((IDisposable)failed).Dispose(); failed=null;
                var allocationType=runtime.GetType().Assembly.GetType("LiberaFx.Unity.LibraGpuOrderedRibbon",true);
                Require((int)allocationType.GetField("liveGenerations",BindingFlags.Static|BindingFlags.NonPublic)
                    .GetValue(null)==8,"Physical pending-fence cohort reservation was lost.");
                Reject(()=>Call(runtime,"RecordGpuRibbonPresentation",afterStillborn,0f,0u,0u,Vector3.zero));
            }
            finally
            {
                stillbornDraw?.Dispose(); rebornDraw?.Dispose(); badDraw?.Dispose(); draw?.Dispose();
                (afterStillborn as IDisposable)?.Dispose(); (stillborn as IDisposable)?.Dispose();
                (descendant as IDisposable)?.Dispose(); (failed as IDisposable)?.Dispose();
                (reborn as IDisposable)?.Dispose(); (dead as IDisposable)?.Dispose();
                (second as IDisposable)?.Dispose(); (first as IDisposable)?.Dispose();
            }
        }
    }
}
