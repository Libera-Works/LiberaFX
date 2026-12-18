using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// A Direct Draw has no lifetime of its own: it lasts while its scope does (Lifetime, natural end, stop) and
// never holds that scope's end. A scope of Direct Draws only is lifetime-less (#194): it stays until it is ended or
// stopped, even with End automatically when idle on.
public static class DirectDrawLifecycleTests
{
    public static void Run()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var finished = Export<Finished>("libera_spawnable_host_root_finished");
            var end = Export<FinishHost>("libera_spawnable_host_finish");
            var release = Export<Handle>("libera_spawnable_host_release");
            ulong Create(byte[] bytes)
            {
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                return host;
            }
            // Advances at 30 fps from `from` to `to`; the first time the root is finished, or -1.
            double Run(ulong host, double from, double to)
            {
                for (var time = from; time <= to + 1e-9; time += 1.0 / 30)
                {
                    Check(advance(host, time, time == 0 ? 0 : 1.0 / 30));
                    Check(finished(host, out var done));
                    if (done != 0) return time;
                }
                return -1;
            }

            // Fireworks: Launch (2 s) and Burst (1.5 s) draw Direct Draw spheres; each scope ends at its
            // Lifetime, so the idle root ends once the last Burst is gone (before: never).
            var fireworks = Create(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(FireworksSample.Create())));
            try
            {
                var at = Run(fireworks, 0, 10);
                Require(at > 3 && at < 5, $"Fireworks ends with its Burst's Lifetime, not held by Direct Draws (finished at {at}).");
            }
            finally { Check(release(fireworks)); }

            // Direct Draws only: nothing ends on its own, so the root stays; a natural end finishes it at once.
            var only = Create(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(DirectDrawTests.Sample(out _))));
            try
            {
                Require(Run(only, 0, 5) < 0, "A root of Direct Draws only stays until it is ended.");
                Check(end(only, -1));
                var at = Run(only, 5 + 1.0 / 30, 6);
                Require(at >= 5 && at < 5.2, $"A natural end is not held by the Direct Draw item (finished at {at}).");
            }
            finally { Check(release(only)); }

            // #194: Direct Ribbons of a Point Set topology have no particle program at all; with End automatically when
            // idle on (the default) the root still stays, from the first frame on.
            var rings = SpawnableGroupPackage.Compile(ParticleSamples.Create(ParticleSamples.PointSetRingsName));
            Require(rings.AutoDestroyWhenIdle, "The rings sample keeps End automatically when idle on.");
            var ringsHost = Create(SpawnableGroupPackageBinary.Serialize(rings));
            try
            {
                Require(Run(ringsHost, 0, 5) < 0, "A root of Direct Ribbons of a Point Set topology stays until it is ended.");
                Check(end(ringsHost, -1));
                var at = Run(ringsHost, 5 + 1.0 / 30, 6);
                Require(at >= 5 && at < 5.2, $"A natural end finishes the rings at once (finished at {at}).");
            }
            finally { Check(release(ringsHost)); }
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("Direct Draw lifecycle: scopes end by their Lifetime; Direct Draws never hold an end.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Check(int result) => Require(result == 0, "Native Direct Draw lifecycle call failed: " + result);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Finished(ulong host, out uint finished);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Handle(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FinishHost(ulong host, double seconds);
}
