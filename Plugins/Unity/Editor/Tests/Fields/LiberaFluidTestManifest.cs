using System;
using System.IO;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // The compiler's GPU work of one scope for the Fluid verifications, twice: name.json (JsonUtility finds node ids and binding values in it
    // for the test's own setup) and name.lfge, the block of a package, which Core (libera_gpu_payload_read) reads and checks.
    internal static class LiberaFluidTestManifest
    {
        [Serializable] internal sealed class Manifest { public Program[] programs = Array.Empty<Program>(); public Fluid[] fluidPrograms = Array.Empty<Fluid>(); }
        [Serializable] internal sealed class Program { public string nodeId; public Delivery delivery; }
        [Serializable] internal sealed class Delivery { public Metadata metadata; public Renderer[] rendererBindings = Array.Empty<Renderer>(); }
        [Serializable] internal sealed class Metadata { public Resource[] resources = Array.Empty<Resource>(); }
        [Serializable] internal sealed class Resource { public string id, kind; }
        [Serializable] internal sealed class Renderer { public double sizeScale; }
        [Serializable] internal sealed class Fluid { public string nodeId; }

        internal static Manifest Parse(string json) => JsonUtility.FromJson<Manifest>(json);

        internal static byte[] Block(string jsonPath) => File.ReadAllBytes(Path.ChangeExtension(jsonPath, ".lfge"));

        // Core reads the block; throws InvalidOperationException when it refuses it.
        internal static void Validate(byte[] block)
        {
            using (NativeGpuPayload.Read(block, null)) { }
        }

        // The first Fluid 2D program's settings as Core read them.
        internal static LiberaFluid2DSettings Settings(byte[] block)
        {
            using (var payload = NativeGpuPayload.Read(block, null)) return LiberaFluid2DSettings.FromCore(payload.Fluid2DSettings(0));
        }
    }
}
