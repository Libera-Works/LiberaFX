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
                    return Native.libera_spawnable_host_set_particle_field_source(Alive, source, field, null, null);
                if (dims.Length != 3 || (long)cells.Length != 4L * dims[0] * dims[1] * dims[2])
                    return NativeResult.InvalidArgument;
                fixed (uint* grid = dims)
                fixed (uint* words = cells)
                    return Native.libera_spawnable_host_set_particle_field_source(Alive, source, field, grid, words);
            }

            internal bool ParticleFieldSourceCollected(uint source) =>
                Native.libera_spawnable_host_particle_field_source_collected(Alive, source, out var collected) == NativeResult.Ok &&
                collected != 0;
        }
    }
}
