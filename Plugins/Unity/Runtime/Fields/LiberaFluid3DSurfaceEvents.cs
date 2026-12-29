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
    /// Spray of water (#399, docs/design/fluid-spray.md): the work list of the fluid writes one particle record for each block of 4 x 4 x 4
    /// cells after the steps of a frame, and the same list makes the Point Set from the live ones (GpuPointSetParticles). The scope installs
    /// it into its GPU particles before they step, so drops are born in the frame that throws them.
    /// </summary>
    internal sealed class LiberaFluid3DSurfaceEvents : IDisposable
    {
        readonly LiberaFluid3DEventsPayload payload;

        internal LiberaGpuPointSetPublish Publish { get; private set; }
        internal ComputeBuffer Records { get; private set; }

        internal static long Bytes(LiberaGpuPointSetPublishPayload publish) =>
            (long)publish.slots * LiberaGpuLayout.FullRows * LiberaGpuLayout.RowStride + ((long)publish.regionWords + publish.scratchWords) * 4;

        internal LiberaFluid3DSurfaceEvents(LiberaFluid3DEventsPayload payload)
        {
            this.payload = payload;
            LiberaGpuModules.Fluid3DSurfaceEvents.Load(); // here, not in the first step
            try
            {
                Records = LiberaGpuLayout.NewParticles((int)payload.publish.slots, LiberaGpuLayout.FullLayout);
                Records.SetData(new byte[Records.count * Records.stride]);
                Publish = new LiberaGpuPointSetPublish(payload.publish);
            }
            catch { Dispose(); throw; }
        }

        /// <summary>For the list that is asked for now.</summary>
        internal NativeGpuWorkFluid3DSpray Give() => new NativeGpuWorkFluid3DSpray
        {
            set = payload.publish.set, amount = payload.amount, fromSpeed = payload.fromSpeed, records = LiberaGpuWork.Give(Records)
        };

        public void Dispose()
        {
            Publish?.Dispose();
            Publish = null;
            Records?.Release();
            Records = null;
        }
    }
}
