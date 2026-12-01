using System;
using System.Threading;
using UnityEngine;

namespace LiberaFx.Unity
{
    // PRIVATE explicit sequential-root policy. GPU-only topology and mesh
    // production; CPU may inspect State for diagnostics, never build/upload it.
    internal sealed class LibraGpuOrderedRibbon
    {
        internal const int MaxCapacity = 256, StateWords = 20;
        internal readonly LibraGpuRibbonSettings settings;
        internal ComputeBuffer links, metrics, vertices, state, emptyLinks, emptyState, guard, emptyGuard;
        internal ComputeBuffer trailMeta, trailSamples, emptyTrailSamples;
        internal ComputeBuffer drawArgs;
        sealed class WidthData
        {
            internal readonly ComputeBuffer buffer;
            int references=1;
            internal WidthData(LibraGpuRibbonSettings settings)
            {
                buffer=new ComputeBuffer(settings.KeyCount*2,16);
                try { buffer.SetData(settings.CopyPackedKeys()); }
                catch { buffer.Release(); throw; }
            }
            internal WidthData Retain() { checked { ++references; } return this; }
            internal void Drop() { if (--references==0) buffer.Release(); }
        }
        WidthData widthData;
        static int liveGenerations;
        internal static bool HasCapacity => Volatile.Read(ref liveGenerations)<8;
        bool reserved, released;
        internal LibraGpuOrderedRibbon(int capacity, bool bootstrap, LibraGpuRibbonSettings settings = null,
            LibraGpuOrderedRibbon previous = null)
        {
            if (capacity <= 0 || capacity > MaxCapacity)
                throw new NotSupportedException("Private GPU Ribbon is bounded to 256 root slots.");
            this.settings = settings ?? previous?.settings ?? LibraGpuRibbonSettings.Legacy(capacity);
            if (this.settings.capacity != capacity || bootstrap != (previous==null) ||
                (previous!=null && !ReferenceEquals(this.settings,previous.settings)))
                throw new NotSupportedException("Private GPU Ribbon fixed settings require a fresh scope.");
            if (Interlocked.Increment(ref liveGenerations)>8)
            {
                Interlocked.Decrement(ref liveGenerations);
                throw new NotSupportedException("Private GPU Ribbon physical-generation capacity exhausted; pending fences are not reusable.");
            }
            reserved=true;
            try
            {
                bool trail=this.settings.trailPoints!=0;
                if (trail)
                {
                    trailMeta=new ComputeBuffer(capacity+1,16);
                    trailSamples=new ComputeBuffer(capacity*this.settings.trailPoints*2,16);
                }
                else
                {
                    links = new ComputeBuffer(capacity, 16);
                    metrics = new ComputeBuffer(capacity*(this.settings.planes+(this.settings.hasProfile?1:0)),16);
                }
                if (this.settings.hasProfile)
                    widthData=previous?.widthData?.Retain() ?? new WidthData(this.settings);
                vertices = new ComputeBuffer(checked(this.settings.VertexCount*3), 16);
                state = new ComputeBuffer(StateWords, 4);
                state.SetData(new uint[StateWords]);
                int words=this.settings.Indirect?12:8;
                guard = new ComputeBuffer(words,4);
                guard.SetData(new uint[words]);
                if (this.settings.Indirect)
                {
                    drawArgs=new ComputeBuffer(4,4,ComputeBufferType.IndirectArguments);
                    drawArgs.SetData(new uint[4]);
                }
                if (bootstrap)
                {
                    emptyLinks = new ComputeBuffer(trail?capacity+1:1,16);
                    emptyState = new ComputeBuffer(StateWords, 4);
                    emptyLinks.SetData(new Vector4[trail?capacity+1:1]);
                    if (trail)
                    {
                        emptyTrailSamples=new ComputeBuffer(capacity*this.settings.trailPoints*2,16);
                        emptyTrailSamples.SetData(new Vector4[capacity*this.settings.trailPoints*2]);
                    }
                    emptyState.SetData(new uint[StateWords]);
                    emptyGuard = new ComputeBuffer(words,4);
                    emptyGuard.SetData(new uint[words]);
                }
            }
            catch { Release(); throw; }
        }
        internal void Record(ComputeShader shader, LibraGpuParticleResources source,
            LibraGpuParticleResources candidate, uint start, uint count, ComputeShader guardShader)
        {
            candidate.EnsureWritable();
            if (shader == null || released || !ReferenceEquals(candidate.ribbon, this) || candidate.receipt == null ||
                candidate.particles.count!=settings.capacity || (source.receipt != null &&
                    (source.ribbon == null || !ReferenceEquals(source.ribbon.settings,settings))))
                throw new NotSupportedException("GPU Ribbon cannot bootstrap missing prior topology from live IDs.");
            int kernel = shader.FindKernel("MainCS");
            shader.SetInt("Capacity", candidate.particles.count);
            shader.SetInt("Start", (int)start);
            shader.SetInt("Count", (int)count);
            shader.SetInt("Bootstrap", source.receipt == null ? 1 : 0);
            shader.SetInt("Planes",settings.planes);
            shader.SetInt("Profile",settings.hasProfile?1:0);
            shader.SetInt("WidthKeyCount",settings.KeyCount);
            shader.SetInt("WidthWaveEnabled",settings.hasWave?1:0);
            shader.SetFloat("WidthScale",settings.widthScale);
            shader.SetFloat("WidthTime",candidate.recordedTime);
            shader.SetVector("WidthWave",settings.wave);
            shader.SetBuffer(kernel, "SourceParticles", source.particles);
            shader.SetBuffer(kernel, "Particles", candidate.particles);
            shader.SetBuffer(kernel, "SourceIds", source.receipt?.ids ?? candidate.receipt.emptyIds);
            shader.SetBuffer(kernel, "Ids", candidate.receipt.ids);
            shader.SetBuffer(kernel, "Births", candidate.receipt.planned);
            shader.SetBuffer(kernel, "ParticleReceipt", candidate.receipt.state);
            shader.SetBuffer(kernel, "ParticleSelector", candidate.receipt.selector);
            shader.SetBuffer(kernel, "PreviousReceipt", source.receipt?.state ?? candidate.receipt.emptyState);
            if (settings.trailPoints!=0)
            {
                shader.SetInt("TrailPoints",settings.trailPoints);
                shader.SetFloat("TrailMinDistance",settings.minDistance);
                shader.SetBuffer(kernel,"PreviousTrailMeta",source.ribbon?.trailMeta ?? emptyLinks);
                shader.SetBuffer(kernel,"PreviousTrailSamples",source.ribbon?.trailSamples ?? emptyTrailSamples);
                shader.SetBuffer(kernel,"TrailMeta",trailMeta);
                shader.SetBuffer(kernel,"TrailSamples",trailSamples);
            }
            else
            {
                shader.SetBuffer(kernel, "PreviousLinks", source.ribbon?.links ?? emptyLinks);
                shader.SetBuffer(kernel, "Links", links);
                shader.SetBuffer(kernel, "Metrics", metrics);
            }
            // Profileless dimensions-only SRV must alias READ-ONLY parent
            // storage, never the current Links/TrailMeta UAV (illegal DX11
            // simultaneous SRV/UAV binding even if only dimensions are read).
            var unusedKeys=settings.trailPoints!=0?source.ribbon?.trailMeta:source.ribbon?.links;
            shader.SetBuffer(kernel,"WidthKeys",widthData?.buffer ?? unusedKeys ?? emptyLinks);
            shader.SetBuffer(kernel, "PreviousState", source.ribbon?.state ?? emptyState);
            shader.SetBuffer(kernel, "Vertices", vertices);
            shader.SetBuffer(kernel, "State", state);
            source.MarkSubmitted(); candidate.MarkSubmitted();
            shader.Dispatch(kernel, 1, 1, 1);
            int guardKernel=guardShader.FindKernel(settings.Indirect?"IndirectCS":"MainCS");
            if (settings.Indirect) guardShader.SetBuffer(guardKernel,"DrawArgs",drawArgs);
            guardShader.SetBuffer(guardKernel,"MeshState",state);
            guardShader.SetBuffer(guardKernel,"ParticleReceipt",candidate.receipt.state);
            guardShader.SetBuffer(guardKernel,"ParticleSelector",candidate.receipt.selector);
            guardShader.SetBuffer(guardKernel,"PreviousGuard",source.ribbon?.guard ?? emptyGuard);
            guardShader.SetBuffer(guardKernel,"PreviousReceipt",source.receipt?.state ?? candidate.receipt.emptyState);
            guardShader.SetBuffer(guardKernel,"PreviousMeshState",source.ribbon?.state ?? emptyState);
            guardShader.SetBuffer(guardKernel,"Guard",guard);
            ulong scope=candidate.receipt.scope, nonce=candidate.receipt.nonce;
            guardShader.SetInts("ExpectedScopeNonce",unchecked((int)scope),unchecked((int)(scope>>32)),
                unchecked((int)nonce),unchecked((int)(nonce>>32)));
            guardShader.SetInt("Capacity",candidate.particles.count);
            guardShader.SetInt("ExpectedSelector",unchecked((int)candidate.receipt.TargetSelector));
            guardShader.SetInt("Bootstrap",source.receipt==null?1:0);
            guardShader.SetInt("Planes",settings.planes);
            guardShader.SetInt("Profile",settings.hasProfile?1:0);
            guardShader.SetInt("TrailPoints",settings.trailPoints);
            guardShader.Dispatch(guardKernel,1,1,1);
        }
        internal static bool Matches(uint[] state, uint[] receipt, uint selector, int capacity,
            int planes=1,int profile=0,int trailPoints=0)
        {
            if (state == null || state.Length != StateWords || receipt == null || receipt.Length != 9 ||
                capacity <= 0 || capacity > MaxCapacity || (planes!=1 && planes!=2) || profile<0 || profile>1 ||
                (trailPoints!=0 && (capacity>64 || trailPoints<2 || trailPoints>8)) || state[0] != 1 || receipt[0] != 1 ||
                (receipt[1] | receipt[2]) == 0 || receipt[2] > 0x7fffffffu ||
                receipt[4] > 0x7fffffffu || receipt[5] > capacity ||
                (receipt[7] | receipt[8]) == 0 || receipt[8] > 0x7fffffffu ||
                (receipt[6] >> 1) == 0 || (receipt[6] >> 1) == 0x7fffffffu ||
                selector != ((((receipt[6] >> 1) + 1) << 1) | ((receipt[6] & 1) ^ 1)) ||
                state[10] != selector || state[11] > capacity ||
                state[14] > (trailPoints!=0?capacity*(trailPoints-1):capacity-1) ||
                state[15] < state[14]*6*planes || state[15] > state[14]*6*planes*(profile!=0?16:1) ||
                state[15]%(6*planes)!=0 || state[16] != (trailPoints!=0?2u:1u) || state[17] != capacity ||
                state[18] != planes-1 || state[19] != (profile|(trailPoints<<8)) || state[12] != receipt[3] || state[13] != receipt[4])
                return false;
            for (int i = 0; i < receipt.Length; ++i) if (state[i + 1] != receipt[i]) return false;
            return (state[11] == 0) == ((state[12] | state[13]) == 0);
        }
        internal void Release()
        {
            if (released) return;
            released=true;
            links?.Release(); metrics?.Release(); vertices?.Release(); state?.Release();
            emptyLinks?.Release(); emptyState?.Release();
            guard?.Release(); emptyGuard?.Release();
            links = metrics = vertices = state = emptyLinks = emptyState = null;
            guard=emptyGuard=null;
            trailMeta?.Release(); trailSamples?.Release(); emptyTrailSamples?.Release();
            trailMeta=trailSamples=emptyTrailSamples=null;
            drawArgs?.Release(); drawArgs=null;
            widthData?.Drop(); widthData=null;
            if (reserved) { reserved=false; Interlocked.Decrement(ref liveGenerations); }
        }
    }
}
