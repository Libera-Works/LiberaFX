using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>The grid of a tagged Fluid 2D / 3D for the readers on the GPU (docs/design/field-kinds.md §7.1, liberafx/engine/Fields/LbFluidField.h),
    /// read and checked by Core against the fluid's settings (libera_gpu_payload_fluid).</summary>
    internal sealed class LiberaFluidFieldGrid
    {
        internal readonly uint[] dims = { 1, 1, 1 };
        internal readonly double[] boxMin = new double[3], boxSize = { 1, 1, 1 };
        internal int CellCount => (int)(dims[0] * dims[1] * dims[2]);
    }

    /// <summary>A fluid as a Fluid Field source (field-kinds.md §7.1): Core reads its coarse grid for the CPU (Source); its readers on the GPU copy
    /// the one that is made here (LiberaFluidGrids, #455).</summary>
    internal sealed class LiberaFluidField : IDisposable
    {
        readonly LiberaFluidFieldGrid grid;
        readonly double[] placement = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }; // domain -> effect, row-major
        uint id; // of the grid; 0 until the host has published

        internal LiberaGpuSource Source { get; }
        /// <summary>Grids made on the GPU (tests).</summary>
        internal int GridsMade { get; private set; }

        LiberaFluidField(LiberaFluidFieldGrid grid, LiberaGpuSource source)
        {
            this.grid = grid;
            Source = source;
        }

        /// <summary>Null: the fluid has no tags, or there is no host.</summary>
        internal static LiberaFluidField Of(LiberaFluidFieldGrid grid, in LiberaGpuSourceScope scope, NativeGpuPayload payload, uint owner, uint index)
        {
            var source = grid == null ? null : LiberaGpuSource.Of(scope, payload, owner, index, LiberaNative.LIBERA_GPU_SOURCE_FLUID_GRID);
            return source == null ? null : new LiberaFluidField(grid, source);
        }

        internal void Place(in Matrix4x4 domainToEffect)
        {
            for (var lane = 0; lane < 16; ++lane) placement[lane] = domainToEffect[lane / 4, lane % 4];
            Source.Place(domainToEffect);
        }

        /// <summary>Before the fluid steps, which overwrites its scratch. Whether somebody reads its grid on the GPU.</summary>
        internal bool BeginStep()
        {
            var state = Source.State;
            id = state.grid;
            LiberaFluidGrids.BeginStep(id);
            return (state.readers & LiberaNative.LIBERA_FLUID_READ_BY_GPU) != 0;
        }

        internal void Made(ComputeBuffer cells)
        {
            LiberaFluidGrids.Made(id, cells, grid, placement);
            ++GridsMade;
        }

        /// <summary>The fluid is switched off: its readers on the GPU find no grid until it steps again.</summary>
        internal void Stop() => LiberaFluidGrids.Remove(id);

        public void Dispose()
        {
            Stop();
            Source.Dispose();
        }
    }

    /// <summary>
    /// The grids of tagged fluids on the GPU (#455, docs/design/fluid-fields.md), as Core's gpu::FluidGridShare for the C++
    /// engines (liberafx/engine/Fields/LbFluidGridShare.h, which says who takes which grid). One table for the whole engine,
    /// because a reader may play in another effect. Main thread.
    /// </summary>
    internal static class LiberaFluidGrids
    {
        internal sealed class Entry
        {
            internal LiberaFluidFieldGrid grid;
            internal ComputeBuffer now, before;
            internal double[] nowMatrix = new double[16], beforeMatrix = new double[16];
            internal bool nowMade, beforeMade, keep;
            internal int frame;
        }

        static readonly int CellsId = Shader.PropertyToID("_Cells"), WorldFieldId = Shader.PropertyToID("_WorldField"),
            KeptId = Shader.PropertyToID("_Kept"), CopyId = Shader.PropertyToID("_Copy");
        static readonly Dictionary<uint, Entry> entries = new Dictionary<uint, Entry>();
        static ComputeShader copy;
        static int installKernel, keepKernel;

        static ComputeShader Copy()
        {
            if (copy) return copy;
            var source = Resources.Load<ComputeShader>("LiberaFluidGridCopy");
            if (!source) throw new InvalidOperationException("The fluid grid shader (LiberaFluidGridCopy) is unavailable.");
            copy = LiberaComputeClone.Of(source);
            copy.hideFlags = HideFlags.DontSave;
            installKernel = copy.FindKernel("Install");
            keepKernel = copy.FindKernel("Keep");
            return copy;
        }

        static void Dispatch(int kernel, int word, int cells)
        {
            LiberaFxReusedArrays.SetFour(copy, CopyId, word, cells, 0, 0);
            copy.Dispatch(kernel, (cells + 63) / 64, 1, 1);
        }

        /// <summary>Before a fluid steps, which overwrites its scratch: keeps the grid that a late reader will need.</summary>
        internal static void BeginStep(uint id)
        {
            if (!entries.TryGetValue(id, out var entry)) return;
            entry.beforeMade = entry.nowMade && entry.keep;
            if (entry.beforeMade)
            {
                entry.before ??= new ComputeBuffer(entry.grid.CellCount, 16);
                Copy().SetBuffer(keepKernel, CellsId, entry.now);
                copy.SetBuffer(keepKernel, KeptId, entry.before);
                Dispatch(keepKernel, 0, entry.grid.CellCount);
                (entry.beforeMatrix, entry.nowMatrix) = (entry.nowMatrix, entry.beforeMatrix); // Made writes the new one
            }
            entry.nowMade = false;
        }

        /// <summary>After FieldGrid wrote the grid of this frame into <paramref name="cells"/>.</summary>
        internal static void Made(uint id, ComputeBuffer cells, LiberaFluidFieldGrid grid, double[] domainToEffect)
        {
            if (id == 0) return;
            if (!entries.TryGetValue(id, out var entry)) entries[id] = entry = new Entry();
            entry.grid = grid;
            entry.now = cells;
            Array.Copy(domainToEffect, entry.nowMatrix, 16);
            entry.nowMade = true;
            entry.frame = Time.frameCount;
        }

        /// <summary>The fluid is gone.</summary>
        internal static void Remove(uint id)
        {
            if (!entries.TryGetValue(id, out var entry)) return;
            entry.before?.Release();
            entries.Remove(id);
        }

        /// <summary>The grid that a reader takes now, or null while there is none (the fluid stands still).</summary>
        internal static Entry Find(uint id, bool late, out ComputeBuffer cells, out double[] matrix)
        {
            cells = null;
            matrix = null;
            if (!entries.TryGetValue(id, out var entry)) return null;
            var tooLate = late && entry.nowMade && entry.frame == Time.frameCount;
            entry.keep |= tooLate;
            if (!(tooLate ? entry.beforeMade : entry.nowMade)) return null;
            cells = tooLate ? entry.before : entry.now;
            matrix = tooLate ? entry.beforeMatrix : entry.nowMatrix;
            return entry;
        }

        internal static void Install(ComputeBuffer cells, ComputeBuffer worldField, uint word, uint count)
        {
            Copy().SetBuffer(installKernel, CellsId, cells);
            copy.SetBuffer(installKernel, WorldFieldId, worldField);
            Dispatch(installKernel, (int)word, (int)count);
        }
    }

    /// <summary>
    /// The fluid grids that one reader's World Field words name. Read takes the words when they are uploaded; Place, after the
    /// fluids of the frame stepped and before the reader does, writes the headers and copies the grids behind the words.
    /// </summary>
    internal sealed unsafe class LiberaFluidGridReader
    {
        const int HeaderWords = 28; // world_field_pack::kLbFluidHeaderWords
        readonly bool late;
        uint[] words = Array.Empty<uint>();
        NativeWorldFieldFluidGrid[] grids = Array.Empty<NativeWorldFieldFluidGrid>();
        int count, gridCount;

        /// <param name="late">The reader is a fluid in a loop: it takes the grid of the frame before.</param>
        internal LiberaFluidGridReader(bool late) => this.late = late;

        /// <summary>The words that the reader's buffer needs: its own and the places of the grids.</summary>
        internal int Read(uint[] source, int sourceCount)
        {
            count = gridCount = 0;
            if (sourceCount == 0) return 0;
            fixed (uint* data = source)
            {
                Require(LiberaNative.libera_world_field_fluid_grids(data, (uint)sourceCount, null, 0, out var found, out var block));
                if (found == 0) return sourceCount;
                if (grids.Length < found) grids = new NativeWorldFieldFluidGrid[found];
                fixed (NativeWorldFieldFluidGrid* output = grids)
                    Require(LiberaNative.libera_world_field_fluid_grids(data, (uint)sourceCount, output, found, out found, out block));
                if (words.Length < sourceCount) words = new uint[source.Length];
                Array.Copy(source, words, sourceCount);
                count = sourceCount;
                gridCount = (int)found;
                return checked((int)block);
            }
        }

        internal void Place(ComputeBuffer worldField)
        {
            for (var index = 0; index < gridCount; ++index)
            {
                var read = grids[index];
                var entry = LiberaFluidGrids.Find(read.grid, late || read.otherEffect != 0, out var cells, out var matrix);
                if (entry == null) continue;
                NativeResult placed;
                fixed (uint* data = words)
                fixed (double* domainToEffect = matrix)
                fixed (double* min = entry.grid.boxMin)
                fixed (double* size = entry.grid.boxSize)
                fixed (uint* dims = entry.grid.dims)
                    placed = LiberaNative.libera_world_field_place_fluid_grid(data, (uint)count, (uint)index, domainToEffect, min, size, dims);
                worldField.SetData(words, (int)read.header, (int)read.header, HeaderWords); // also of a fluid scaled to nothing: no point is in it
                if (placed != NativeResult.Ok) continue;
                LiberaFluidGrids.Install(cells, worldField, read.cells, read.cellCount);
            }
        }

        static void Require(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("The fluid grids of the World Fields are invalid: " + result + ".");
        }
    }
}
