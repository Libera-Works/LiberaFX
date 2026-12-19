using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// Verification only: runs one LGPK packet of the shared interpreter (kernel Simulate of
    /// Resources/LiberaGpuParticle.compute) over caller-supplied particles, with no emitter, flow
    /// or presentation. Canonical math, noise and flow-map checks compare its results with the
    /// Core references, exactly as every engine executes the same packets.
    /// </summary>
    internal static class LiberaGpuInterpreterProbe
    {
        internal static void Run(byte[] packet, LiberaGpuParticle[] particles, Texture[] flowMaps = null,
            float deltaTime = 0, float time = 0)
        {
            if (packet == null || packet.Length < LiberaGpuProgram.BlockBytes || packet.Length % 16 != 0 ||
                particles == null || particles.Length == 0)
                throw new ArgumentException("A packet and particles are required.");
            var source = Resources.Load<ComputeShader>("LiberaGpuParticle");
            if (source == null || !source.HasKernel("Simulate")) throw new InvalidOperationException("The shared interpreter is missing.");
            var registerCount = BitConverter.ToUInt32(packet, 16);
            var customStride = BitConverter.ToUInt32(packet, 52);
            var compute = UnityEngine.Object.Instantiate(source);
            var words = new uint[packet.Length / 4];
            Buffer.BlockCopy(packet, 0, words, 0, packet.Length);
            ComputeBuffer particleBuffer = null, custom = null, registers = null, instructions = null,
                volume = null, world = null, mappings = null, trace = null, events = null, spawnState = null;
            try
            {
                var count = particles.Length;
                particleBuffer = new ComputeBuffer(count, LiberaGpuLayout.ParticleStride);
                particleBuffer.SetData(particles);
                custom = new ComputeBuffer(Math.Max(1, (int)(count * customStride)), 4);
                custom.SetData(new uint[custom.count]);
                registers = new ComputeBuffer(Math.Max(1, (int)(count * Math.Max(1u, registerCount))), 4); // #225: register words
                instructions = new ComputeBuffer(words.Length / 4, 16);
                instructions.SetData(words);
                volume = new ComputeBuffer(1, 16);
                world = new ComputeBuffer(1, 4);
                // Field rows, then the #128 Owner Discontinuity rows (none: zeros, identity Delta Matrix).
                mappings = new ComputeBuffer(LiberaGpuParticleRuntime.FieldMappingRowCount, 16);
                mappings.SetData(LiberaGpuParticleRuntime.NewFieldMappings());
                trace = new ComputeBuffer(1, 4);
                events = new ComputeBuffer(count * 2, LiberaGpuLayout.ParticleStride); // #175: room for packets that record Event Points
                spawnState = new ComputeBuffer(16, 4); // #212: bound, never read (no event spawn)
                spawnState.SetData(new uint[16]);
                var kernel = compute.FindKernel("Simulate");
                compute.SetBuffer(kernel, "_Particles", particleBuffer);
                compute.SetBuffer(kernel, "_CustomData", custom);
                compute.SetBuffer(kernel, "_Registers", registers);
                compute.SetBuffer(kernel, "_Instructions", instructions);
                compute.SetBuffer(kernel, "_VolumeFields", volume);
                compute.SetBuffer(kernel, "_WorldFieldData", world);
                compute.SetBuffer(kernel, "_FieldMappings", mappings);
                compute.SetBuffer(kernel, "_Instances", mappings); // #274: not read by one system
                compute.SetBuffer(kernel, "_Trace", trace);
                compute.SetBuffer(kernel, "_Events", events);
                compute.SetBuffer(kernel, "_SpawnState", spawnState);
                for (var slot = 0; slot < LiberaGpuParticleRuntime.MaxTextureSlots; ++slot)
                {
                    var texture = flowMaps != null && slot < flowMaps.Length ? flowMaps[slot] : null;
                    compute.SetTexture(kernel, "_FlowMap" + slot, texture ? texture : Texture2D.blackTexture);
                }
                compute.SetInt("_Capacity", count);
                compute.SetInt("_SpawnStart", 0);
                compute.SetInt("_SpawnCount", 0);
                compute.SetFloat("_DeltaTime", deltaTime);
                compute.SetFloat("_Time", time);
                compute.SetInt("_EmitterSeed", 1);
                compute.SetInt("_SpawnTotal", 0);
                compute.SetInt("_WorldFieldWordCount", 0);
                compute.SetInt("_TracePass", 0);
                compute.SetInt("_TraceCount", 0);
                compute.SetVector("_EmitterPosition", Vector4.zero);
                compute.SetVectorArray("_EmitterRows", new[] { new Vector4(1, 0, 0, 0), new Vector4(0, 1, 0, 0),
                    new Vector4(0, 0, 1, 0), new Vector4(0, 0, 0, 1) });
                compute.Dispatch(kernel, (count + 63) / 64, 1, 1);
                particleBuffer.GetData(particles);
            }
            finally
            {
                particleBuffer?.Release(); custom?.Release(); registers?.Release(); instructions?.Release();
                volume?.Release(); world?.Release(); mappings?.Release(); trace?.Release(); events?.Release(); spawnState?.Release();
                UnityEngine.Object.DestroyImmediate(compute);
            }
        }
    }
}
