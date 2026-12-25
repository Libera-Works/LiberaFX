using System;
using System.Collections.Generic;

namespace LiberaFx.Unity
{
    // Fluid Field sources of a render scope (docs/design/field-kinds.md §7.1): each tagged Fluid 2D / 3D's
    // coarse grid handed to the native host for Collect Libera Fluids Fields.
    internal sealed partial class LiberaFxRenderScope
    {
        // source -> whether the host holds a read-back (flowing) grid rather than a still one.
        private readonly Dictionary<uint, bool> fluidFieldSources = new Dictionary<uint, bool>();
        private NativeInstance.NativeSpawnableHostBase fluidFieldHost;

        // Each fluid is registered standing still first, so the next advance tells whether a Field collects its tags; then
        // fresh grids (a few frames late) while something on the CPU reads it, and a still one again once nothing does.
        private void HandOffFluidFieldSources(NativeInstance.NativeSpawnableHostBase host)
        {
            if (host == null) return;
            foreach (var fluid in fluidPrograms)
                if (fluid.FluidField != null) HandOffFluidField(host, FieldSourceId(fluid.NodeId), fluid.FluidField, fluid.Stopped);
            foreach (var volume in volumePrograms)
                if (volume.FluidField != null) HandOffFluidField(host, FieldSourceId(volume.NodeId), volume.FluidField, volume.Stopped);
        }

        private void HandOffFluidField(NativeInstance.NativeSpawnableHostBase host, uint source, LiberaFluidFieldReadback field, bool stopped)
        {
            fluidFieldHost = host;
            var grid = field.Grid;
            var registered = fluidFieldSources.TryGetValue(source, out var flowing);
            field.Readers = registered && !stopped ? host.FluidFieldSourceReaders(source) : 0;
            var collected = (field.Readers & NativeInstance.NativeSpawnableHostBase.FluidReadByCpu) != 0;
            var fresh = field.Consume(out var cells, out var domainToEffect);
            var flows = fresh && collected && cells.Length == grid.CellCount * 4;
            if (registered && !flows && (collected || !flowing)) return;
            if (!flows)
            {
                cells = null;
                domainToEffect = field.Placement;
            }
            var result = host.SetFluidFieldSource(source, grid.tags, domainToEffect, grid.boxMin, grid.boxSize, grid.dims, cells);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Cannot hand a fluid to the World Field: " + result + ".");
            fluidFieldSources[source] = flows;
            if (registered) return;
            ScopeFieldSource(host, NativeInstance.NativeSpawnableHostBase.FieldSourceFluid, source);
            result = host.SetFluidGrid(source, grid.gpu.dims, out var gridId);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Cannot name the grid of a fluid of the World Field: " + result + ".");
            field.GridId = gridId;
        }

        // The scope's instance is gone: its fluids stop being Fluid Field sources.
        private void ReleaseFluidFieldSources()
        {
            if (fluidFieldHost == null) return;
            try
            {
                foreach (var source in fluidFieldSources.Keys) fluidFieldHost.SetFluidFieldSource(source, null, null, null, null, null, null);
            }
            catch (ObjectDisposedException) { }
            fluidFieldSources.Clear();
            fluidFieldHost = null;
        }
    }
}
