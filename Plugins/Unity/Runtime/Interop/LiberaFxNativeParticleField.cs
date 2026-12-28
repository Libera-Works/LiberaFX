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
                if (dims == null || cells == null)
                    return LiberaNative.libera_spawnable_host_set_particle_field_source(Alive, source, field, null, null);
                if (dims.Length != 3 || (long)cells.Length != 4L * dims[0] * dims[1] * dims[2])
                    return NativeResult.InvalidArgument;
                fixed (uint* grid = dims)
                fixed (uint* words = cells)
                    return LiberaNative.libera_spawnable_host_set_particle_field_source(Alive, source, field, grid, words);
            }

            internal bool ParticleFieldSourceCollected(uint source) =>
                LiberaNative.libera_spawnable_host_particle_field_source_collected(Alive, source, out var collected) == NativeResult.Ok &&
                collected != 0;

            // LIBERA_FIELD_SOURCE_*: the lists of Field sources, each with its own ids.
            internal const uint FieldSourceGpuPoints = 0, FieldSourceFluid = 1, FieldSourceParticleGrid = 2;

            // #377: the scope a source plays in, once after it is registered: in a placed effect with Fields of its own the
            // source belongs to that effect. Null container and instance 0: the root effect.
            internal NativeResult SetFieldSourceScope(uint kind, uint source, byte[] containerId, ulong instance)
            {
                var bytes = containerId ?? CpuRootScopeContainer;
                if (bytes.Length != 16) return NativeResult.InvalidArgument;
                fixed (byte* container = bytes)
                    return LiberaNative.libera_spawnable_host_set_field_source_scope(Alive, kind, source, container, instance);
            }

            // #377: where the Fields that the scope reads stand (effect space); the box of a Particle Field counts from there.
            internal NativeResult FieldOrigin(byte[] containerId, ulong instance, double[] origin)
            {
                var bytes = containerId ?? CpuRootScopeContainer;
                if (bytes.Length != 16 || origin == null || origin.Length != 3) return NativeResult.InvalidArgument;
                fixed (byte* container = bytes)
                fixed (double* output = origin)
                    return LiberaNative.libera_spawnable_host_field_origin(Alive, container, instance, output);
            }
        }
    }
}
