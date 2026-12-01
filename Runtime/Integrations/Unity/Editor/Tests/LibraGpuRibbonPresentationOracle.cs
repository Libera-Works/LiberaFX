using System;
using System.Collections;
using System.Reflection;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // Opt-in diagnostic coroutine for a caller-owned, fresh, root/identity
    // PlayMode runtime configured with the existing builtin-white Emitter
    // fixture. It neither enters PlayMode nor modifies persistent settings.
    // Only the verification oracle reads back, after the actual draw fence.
    public static class LibraGpuRibbonPresentationOracle
    {
        const BindingFlags Private = BindingFlags.Instance | BindingFlags.NonPublic;
        static object Call(object owner, string name, params object[] args) =>
            owner.GetType().GetMethod(name, Private).Invoke(owner, args);
        static object Field(object owner, string name) =>
            owner.GetType().GetField(name, Private).GetValue(owner);
        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
        static bool Near(Vector3 a, Vector3 b) => (a-b).sqrMagnitude<1e-8f;

        public static IEnumerator VerifySingleChain(LibraGpuParticleRuntime runtime)
        {
            if (runtime == null || !Application.isPlaying || runtime.Capacity<2)
                throw new ArgumentException("Fresh configured PlayMode fixture with at least two slots required.");
            object first=null, second=null;
            IDisposable draw=null;
            try
            {
                Call(runtime, "BeginGpuRibbonPresentation");
                first=Call(runtime, "RecordGpuRibbonPresentation", null, .125f, 0u, 1u, Vector3.zero);
                second=Call(runtime, "RecordGpuRibbonPresentation", first, .125f, 1u, 1u,
                    new Vector3(.25f,0,0));
                draw=(IDisposable)Call(runtime, "DrawGpuRibbonPresentation", second, Matrix4x4.identity);
                var deadline=Time.realtimeSinceStartup+30f;
                while (!(bool)Call(draw, "Complete"))
                {
                    if (Time.realtimeSinceStartup>deadline)
                        throw new TimeoutException("GPU Ribbon final-consumer fence did not complete.");
                    yield return null;
                }
                var owner=Field(second, "owner");
                var ribbon=Field(owner, "ribbon");
                var state=new uint[20];
                var guard=new uint[8];
                var particles=new LibraGpuParticle[runtime.Capacity];
                var vertices=new Vector4[18];
                ((ComputeBuffer)Field(ribbon, "state")).GetData(state);
                ((ComputeBuffer)Field(ribbon, "guard")).GetData(guard);
                ((ComputeBuffer)Field(owner, "particles")).GetData(particles);
                ((ComputeBuffer)Field(ribbon, "vertices")).GetData(vertices, 0, 0, vertices.Length);
                Require(state[0]==1 && state[14]==1 && state[15]==6 && state[16]==1 && guard[0]==1,
                    "Real GPU receipt/guard or single edge did not publish.");
                Require(particles[0].alive==1 && particles[1].alive==1,
                    "Fixture must leave both actual particles alive.");
                var a=((Vector3)vertices[0]+(Vector3)vertices[3])*.5f;
                var b=((Vector3)vertices[6]+(Vector3)vertices[15])*.5f;
                Require(Near(a, particles[0].positionAge) && Near(b, particles[1].positionAge),
                    "GPU mesh endpoints differ from actual simulation positions.");
                Require(vertices[1]==particles[0].color && vertices[7]==particles[1].color,
                    "GPU mesh colors differ from actual particles.");
                Require(Mathf.Abs(vertices[0].w)<1e-5f && Mathf.Abs(vertices[6].w-1)<1e-5f,
                    "GPU mesh path UV was not normalized.");
            }
            finally
            {
                draw?.Dispose(); // A pending/uncertain fence deliberately retains its resources.
                (second as IDisposable)?.Dispose();
                (first as IDisposable)?.Dispose();
            }
        }
    }
}
