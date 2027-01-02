using System.Runtime.InteropServices;
using LiberaFx;

/// <summary>libera_render_graph_evaluate. The particles are the record that is generated from Core's header, so a test never says how large one is.</summary>
[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
internal delegate int GraphEvaluate(nint graph, NativeRenderParticle[] particles, ulong count, nint custom, ulong customStride, double[] output);

internal static unsafe class RenderParticles
{
    /// <summary>One particle for a Render Graph. What is not given is 0, the orientation too; it lives for a second.</summary>
    public static NativeRenderParticle[] One(double[]? position = null, double[]? velocity = null, double[]? color = null, double[]? size = null, double age = 0, double life = 1,
        ulong id = 0, double rotation = 0, double[]? orientation = null, double random = 0)
    {
        var particle = new NativeRenderParticle { age = age, life = life, id = id, rotation = rotation, random = random };
        Put(position, particle.position, 3);
        Put(velocity, particle.velocity, 3);
        Put(color, particle.color, 4);
        Put(size, particle.size, 2);
        Put(orientation, particle.orientation, 4);
        return [particle];

        static void Put(double[]? from, double* to, int count) => from?.AsSpan().CopyTo(new(to, count));
    }
}
