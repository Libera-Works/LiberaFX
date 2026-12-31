using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // W6-3 / W8-5, #120 (field-kinds.md §10.6): this program's particles as a World Field source and in the Particle Fields they feed. After each
    // step they are read back while a Field takes them; Core says when, and hands them over (LiberaGpuSource).
    public sealed partial class LiberaGpuParticleRuntime
    {
        readonly List<LiberaGpuSource> sources = new List<LiberaGpuSource>();

        /// <param name="points">The program is a World Field source.</param>
        /// <param name="fields">How many Particle Fields it feeds.</param>
        internal void ConfigureSources(bool points, uint fields, in LiberaGpuSourceScope scope)
        {
            ReleaseSources();
            // The shaders here, not in the first step.
            if (points)
            {
                LiberaGpuModules.FieldReduce.Load();
                Add(scope, LiberaNative.LIBERA_GPU_SOURCE_POINTS, 0);
            }
            if (fields != 0) LiberaGpuModules.FieldGather.Load();
            for (var field = 0u; field < fields; ++field) Add(scope, LiberaNative.LIBERA_GPU_SOURCE_PARTICLE_GRID, field);
        }

        void Add(in LiberaGpuSourceScope scope, uint kind, uint entry)
        {
            var source = LiberaGpuSource.Of(scope, gpuProgram.Payload, LiberaNative.LIBERA_GPU_SOURCE_OF_PROGRAM, gpuProgram.Index, kind, entry);
            if (source != null) sources.Add(source);
        }

        internal int SourceCount => sources.Count;
        internal LiberaGpuSource Source(int index) => sources[index];

        /// <summary>By the system's Draw Matrix (effect space).</summary>
        internal void PlaceSources(in Matrix4x4 draw)
        {
            foreach (var source in sources) source.Place(draw);
        }

        void ReadSources(LiberaGpuParticleResources state)
        {
            if (sources.Count == 0) return;
            LiberaGpuWork.Clear(); // an exception may have left some
            foreach (var source in sources) LiberaGpuWork.AddSource(source, state.particles, program.particleLayout, program.capacity);
            LiberaGpuWork.Run();
        }

        void ReleaseSources()
        {
            foreach (var source in sources) source.Dispose();
            sources.Clear();
        }
    }
}
