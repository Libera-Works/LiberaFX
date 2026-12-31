namespace LiberaFx.Unity
{
    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            // Particle Field (docs/design/field-kinds.md §10.6): a GPU particle system's gathered grid for Field table
            // row `field`, read back from the GPU. dims: 3 axes of 1..64 cells (at most 32768 in all); cells: 4
            // fixed-point words a cell, x fastest (liberafx/engine/Fields/LbParticleField.h). Null dims or cells remove the source.
            internal NativeResult SetParticleFieldSource(uint source, uint field, uint[] dims, uint[] cells)
            {
                if (dims == null || cells == null) return Core.SetParticleFieldSource(source, field, null, null);
                return dims.Length != 3 || (long)cells.Length != 4L * dims[0] * dims[1] * dims[2]
                    ? NativeResult.InvalidArgument : Core.SetParticleFieldSource(source, field, dims, cells);
            }

            internal bool ParticleFieldSourceCollected(uint source) => Core.ParticleFieldSourceCollected(source, out var collected) == NativeResult.Ok && collected != 0;

            // #377: the scope a source (kind: LIBERA_FIELD_SOURCE_*) plays in, once after it is registered: in a placed effect with Fields of its own the
            // source belongs to that effect. Null container and instance 0: the root effect.
            internal NativeResult SetFieldSourceScope(uint kind, uint source, byte[] containerId, ulong instance) =>
                Core.SetFieldSourceScope(kind, source, containerId ?? RootScope, instance);

            // #377: where the Fields that the scope reads stand (effect space); the box of a Particle Field counts from there.
            internal NativeResult FieldOrigin(byte[] containerId, ulong instance, double[] origin)
            {
                if (origin == null || origin.Length != 3) return NativeResult.InvalidArgument;
                fixed (double* output = origin) return Core.FieldOrigin(containerId ?? RootScope, instance, output);
            }
        }
    }
}
