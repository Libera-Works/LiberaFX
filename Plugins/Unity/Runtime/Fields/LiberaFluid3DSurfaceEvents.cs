using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // A Point Set that the water of a Fluid 3D fills (#399), read and checked by Core (libera_gpu_payload_fluid3d_events).
    // amount: points a second from a square metre at full strength; fromSpeed: m/s.
    internal sealed class LiberaFluid3DEventsPayload
    {
        internal LiberaGpuPointSetPublishPayload publish;
        internal float amount, fromSpeed;
    }

    /// <summary>
    /// Spray of water (#399, docs/design/fluid-spray.md): the SDK module Fluid3DSurfaceEvents writes one particle record for each
    /// block of 4 x 4 x 4 cells after the steps of a frame, and GpuPointSetParticles makes the Point Set from the live ones. The
    /// scope installs it into its GPU particles before they step, so drops are born in the frame that throws them.
    /// </summary>
    internal sealed unsafe class LiberaFluid3DSurfaceEvents : IDisposable
    {
        const string ShaderName = "LiberaFluid3DSurfaceEvents";
        static readonly int PublishedId = Shader.PropertyToID("_Published"), RecordsId = Shader.PropertyToID("_Records"),
            DomainToEffectId = Shader.PropertyToID("_DomainToEffect"), CellsId = Shader.PropertyToID("_Cells"),
            DomainId = Shader.PropertyToID("_Domain"), ColorId = Shader.PropertyToID("_Color"), RuleId = Shader.PropertyToID("_Rule");

        readonly LiberaFluid3DEventsPayload payload;
        readonly uint seed;
        ComputeShader compute;
        ComputeBuffer records;
        bool sprayed;

        internal LiberaGpuPointSetPublish Publish { get; private set; }

        internal static long Bytes(LiberaGpuPointSetPublishPayload publish) =>
            (long)publish.slots * LiberaGpuLayout.ParticleStride + ((long)publish.regionWords + publish.scratchWords) * 4;

        internal LiberaFluid3DSurfaceEvents(LiberaFluid3DEventsPayload payload, uint seed)
        {
            this.payload = payload;
            this.seed = seed;
            var source = Resources.Load<ComputeShader>(ShaderName);
            if (!source) throw new InvalidOperationException("The shader " + ShaderName + " is unavailable.");
            try
            {
                compute = LiberaComputeClone.Of(source);
                compute.hideFlags = HideFlags.DontSave;
                records = LiberaGpuLayout.NewParticles((int)payload.publish.slots);
                records.SetData(new byte[records.count * records.stride]);
                Publish = new LiberaGpuPointSetPublish(payload.publish);
            }
            catch { Dispose(); throw; }
        }

        /// <summary>The points of this frame; seconds 0 clears what the last frame left. step: the frames with a step since the start.</summary>
        internal void Throw(ref NativeFluid3DSettings settings, ComputeBuffer published, Matrix4x4 domainToEffect, double seconds, uint step)
        {
            if (seconds <= 0 && !sprayed) return;
            var matrix = stackalloc float[16];
            for (var index = 0; index < 16; ++index) matrix[index] = domainToEffect[index]; // both column-major
            var blocks = stackalloc uint[3];
            NativeFluid.Require(NativeFluid.libera_fluid3d_events(ref settings, payload.publish.set, payload.amount, payload.fromSpeed,
                matrix, seconds, seed, step, out var constants, blocks), "libera_fluid3d_events");
            compute.SetMatrix(DomainToEffectId, domainToEffect);
            compute.SetInts(CellsId, (int)constants.cells[0], (int)constants.cells[1], (int)constants.cells[2], (int)constants.cells[3]);
            compute.SetVector(DomainId, Vector(constants.domain));
            compute.SetVector(ColorId, Vector(constants.color));
            compute.SetVector(RuleId, Vector(constants.rule));
            compute.SetBuffer(0, PublishedId, published);
            compute.SetBuffer(0, RecordsId, records);
            compute.Dispatch(0, (int)(blocks[0] + 3) / 4, (int)(blocks[1] + 3) / 4, (int)(blocks[2] + 3) / 4);
            Publish.SnapshotParticles(records);
            sprayed = seconds > 0;
        }

        static Vector4 Vector(float* v) => new Vector4(v[0], v[1], v[2], v[3]);

        public void Dispose()
        {
            Publish?.Dispose();
            Publish = null;
            records?.Release();
            records = null;
            if (compute)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(compute);
                else UnityEngine.Object.DestroyImmediate(compute);
            }
            compute = null;
        }
    }
}
