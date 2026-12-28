// The smallest engine in C# (docs/site/custom-engine.md): it plays an effect for two seconds and prints what is alive.
//   dotnet run --project Samples/OwnEngine.CSharp -p:LiberaFxNative=<path to liberafx_native> -- <effect>.lfxp
using System;
using System.IO;
using LiberaFx;

internal static unsafe class Program
{
    private static int Main(string[] arguments)
    {
        if (arguments.Length != 1)
        {
            Console.Error.WriteLine("Name one compiled effect (.lfxp).");
            return 2;
        }
        if (LiberaNative.libera_abi_version() != 1) throw new NotSupportedException("The library and the declarations do not fit.");

        var package = File.ReadAllBytes(arguments[0]);
        ulong host;
        fixed (byte* bytes = package) // the library copies what it needs
            Check(LiberaNative.libera_spawnable_host_create(bytes, (ulong)package.Length, 0, 0, 128, 10000, out host));
        try
        {
            const double step = 1.0 / 60;
            ulong most = 0;
            for (var frame = 0; frame <= 120; ++frame)
            {
                Check(LiberaNative.libera_spawnable_host_advance(host, frame * step, frame == 0 ? 0 : step));
                // An engine draws here: libera_render_describe says what, the Render Graph where.
                var alive = new NativeEffectStatistics { structSize = (uint)sizeof(NativeEffectStatistics) };
                Check(LiberaNative.libera_spawnable_host_statistics(host, ref alive));
                most = Math.Max(most, alive.cpuParticles);
                if (frame % 30 == 0) Console.WriteLine($"{frame * step:0.0} s: {alive.cpuParticles} particles of {alive.systems} systems");
            }
            Console.WriteLine($"Played. At most {most} particles were alive.");
            return most > 0 ? 0 : 1;
        }
        finally
        {
            LiberaNative.libera_spawnable_host_release(host);
        }
    }

    private static void Check(NativeResult result)
    {
        if (result != NativeResult.Ok) throw new InvalidOperationException("LIBERA FX: " + result);
    }
}
