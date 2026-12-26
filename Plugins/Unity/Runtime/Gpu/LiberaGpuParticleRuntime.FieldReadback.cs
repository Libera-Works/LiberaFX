using System;

namespace LiberaFx.Unity
{
    // W6-3 / W8-5: this program's particles as a World Field source, reduced and read back after each step.
    public sealed partial class LiberaGpuParticleRuntime
    {
        LiberaGpuFieldReadback fieldReadback;

        /// <summary>The program's World Field source (validated payload; null or no tags: not a source).</summary>
        internal void ConfigureFieldSource(LiberaGpuFieldSourcePayload source)
        {
            RejectSelectedMutation();
            ReleaseFieldReadback();
            if (source != null && source.IsSource) fieldReadback = new LiberaGpuFieldReadback(source);
        }

        internal bool IsFieldSource => fieldReadback != null;
        internal int FieldPointDeliveries => fieldReadback?.Deliveries ?? 0;

        /// <summary>Reduce and read back only while a Field collects the source's tags.</summary>
        internal void SetFieldReduceEnabled(bool enabled)
        {
            if (fieldReadback != null) fieldReadback.Enabled = enabled;
        }

        /// <summary>The newest representative points (simulation space) and their cell ids, once.</summary>
        internal bool ConsumeFieldPoints(out double[] points, out ulong[] ids)
        {
            points = Array.Empty<double>();
            ids = Array.Empty<ulong>();
            return fieldReadback != null && fieldReadback.Consume(out points, out ids);
        }

        void ReduceFieldSource(LiberaGpuParticleResources state) => fieldReadback?.Step(state.particles, program.capacity);

        void ReleaseFieldReadback()
        {
            fieldReadback?.Dispose();
            fieldReadback = null;
        }
    }
}
