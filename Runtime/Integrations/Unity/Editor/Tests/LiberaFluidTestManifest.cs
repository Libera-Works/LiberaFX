using System;
using System.Linq;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // A compiler GPU program manifest for the Fluid verifications. JsonUtility only finds node ids and binding values
    // for the test's own setup; Core (libera_gpu_payload_read) reads and checks the manifest itself.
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

        // The container snapshots of one scope holding every program of the manifest.
        internal static string Containers(string json)
        {
            var manifest = Parse(json);
            return "[" + string.Join(",", manifest.programs.Select(item => item.nodeId)
                .Concat(manifest.fluidPrograms.Select(item => item.nodeId))
                .Select(id => "{\"id\":\"" + id + "\"}")) + "]";
        }

        // Core reads the manifest; throws InvalidOperationException when it rejects it.
        internal static void Validate(string json)
        {
            using (Read(json)) { }
        }

        // The first Fluid 2D program's settings as Core read them.
        internal static LiberaFluid2DSettings Settings(string json)
        {
            using (var payload = Read(json)) return LiberaFluid2DSettings.FromCore(payload.Fluid2DSettings(0));
        }

        private static NativeGpuPayload Read(string json) =>
            NativeGpuPayload.Read(Encoding.UTF8.GetBytes(Containers(json)), Encoding.UTF8.GetBytes(json), null);
    }
}
