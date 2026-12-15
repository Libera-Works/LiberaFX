using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #175 box 7 visual checks (docs/design/visual-checks.md): ParticleSamples.DecalSoftVisualCheck compiled for the engine
// captures (Unreal Libera.Runtime.VisualDecalSoft, Godot visual_decal_soft_smoke, Unity LiberaVisualDecalSoftVerification).
// --visual-check-fixtures DIR writes visual-check.lfxp and visual-check.txt ("turn <degrees>").
internal static class VisualCheckFixtures
{
    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = ParticleSamples.DecalSoftVisualCheck();
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(directory, "visual-check.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllLines(Path.Combine(directory, "visual-check.txt"),
            [$"turn {ParticleSamples.VisualCheckTurn.ToString(System.Globalization.CultureInfo.InvariantCulture)}"]);
        // #226 the sort row's GPU Particles, "Gpu <id>" (Unity binds each GPU program by node id).
        File.WriteAllLines(Path.Combine(directory, "visual-check.nodes.txt"),
            graph.Nodes.Where(node => node.Kind.Value == "GpuParticle").Select(node => $"Gpu {node.Id:D}"));
        // The twin sprites live (one particle each) on the native runtime.
        var library = System.Runtime.InteropServices.NativeLibrary.Load(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => System.Runtime.InteropServices.Marshal.GetDelegateForFunctionPointer<T>(System.Runtime.InteropServices.NativeLibrary.GetExport(library, name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        try
        {
            for (var frame = 0; frame <= 30; ++frame) Check(Export<Advance>("libera_spawnable_host_advance")(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
            foreach (var name in new[] { ParticleSamples.VisualCheckSoftName, ParticleSamples.VisualCheckHardName,
                         ParticleSamples.VisualCheckBuiltInSoftName, ParticleSamples.VisualCheckBuiltInHardName,
                         ParticleSamples.VisualCheckBuiltInFadeName })
            {
                Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, graph.Nodes.Single(node => node.Name == name).Id.ToByteArray(true), out var alive));
                if (alive != 1) throw new InvalidOperationException($"{name}: {alive} particles alive, expected 1.");
            }
            // #226 every CPU sort pair keeps its two particles.
            foreach (var (_, gpu, mode, method) in ParticleSamples.VisualCheckSortRow.Where(item => !item.Gpu))
            {
                var name = $"Sort CPU {mode} {method}";
                Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, graph.Nodes.Single(node => node.Name == name).Id.ToByteArray(true), out var alive));
                if (alive != 2) throw new InvalidOperationException($"{name}: {alive} particles alive, expected 2.");
            }
        }
        finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
        Console.WriteLine($"Visual check fixtures written to {directory}.");
        }

    private static void Check(int result) { if (result != 0) throw new InvalidOperationException($"Native call failed: {result}."); }
    [System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
}
