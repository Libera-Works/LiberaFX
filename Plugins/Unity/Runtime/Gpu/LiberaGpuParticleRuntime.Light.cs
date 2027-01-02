using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #150 GPU Light Renderer ("builtin:light", docs/site/light-renderer.md). A fake light never leaves the GPU: a camera whose
    // view the card's box reaches has the Render Graph evaluated once a step, and LiberaFxFakeLights makes lights of the rows.
    // Engine lights are objects of the scene: the rows are read back as for a GPU Decal Renderer,
    // Core chooses among them, and the lights follow the particles 2-3 frames late.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        LiberaGpuRowsReadback lightReadback;
        LiberaFxFakeLights.Rows fakeLights;
        LiberaFxEngineLights engineLights;
        LiberaFxLightCard lightCard;
        bool lightStale;

        internal int LightCapacity => program.capacity;
        internal float LightUnits => LiberaFxDrawSort.UnitsPerMetre(effectToWorld);
        internal LiberaFxEngineLights EngineLightObjects => engineLights;
        internal int LightEvaluations { get; private set; }

        internal void ConfigureLight(string nodeId, LiberaFxDrawSort sort)
        {
            if (!IsConfigured || !gpuProgram.IsLight || !gpuProgram.HasRenderGraph) throw new InvalidOperationException("Configure a GPU light program first.");
            ReleaseLight();
            lightStale = true;
            lightCard = new LiberaFxLightCard(gpuProgram.EngineLights, gpuProgram.LightMaximum, gameObject.transform);
            engineLights = new LiberaFxEngineLights(transform, nodeId);
            lightReadback = new LiberaGpuRowsReadback(program.capacity * gpuProgram.renderStride);
            if (!gpuProgram.EngineLights) fakeLights = LiberaFxFakeLights.Add(this, sort);
        }

        // After a simulation step. Fake lights wait for a camera that sees them.
        unsafe void StepLights(LiberaGpuParticleResources state, Camera camera)
        {
            if (engineLights == null) return;
            lightStale = true;
            var ticket = PlaceLights(LiberaFxLodViews.DrawnAnywhere(drawSort, transform));
            if (ticket == 0) return;
            var stamp = stackalloc double[16];
            for (var lane = 0; lane < 12; ++lane) stamp[lane] = effectToWorld[lane / 4, lane % 4];
            stamp[12] = elapsed;
            stamp[13] = BitConverter.Int64BitsToDouble((long)ticket);
            if (!lightReadback.Ask(stamp, out var tag)) return;
            if (EvaluateLights(state, camera)) lightReadback.Copy(work.Rows, tag);
            else LiberaGpuCopies.Lost(tag);
        }

        bool EvaluateLights(LiberaGpuParticleResources state, Camera camera)
        {
            LiberaFxLodViews.WarnDecalCameras(gpuProgram.LightViewDependent, drawSort, transform); // #285: one camera, as a decal
            var view = LiberaFxRenderViewFilter.EffectCamera(drawSort.renderView, transform, gpuProgram.LightViewDependent, camera, once: true);
            if (!EvaluateRenderGraph(state, view)) return false;
            state.MarkSubmitted();
            ++LightEvaluations;
            return true;
        }

        // Whether camera may see a light: its box holds what the lights reach. The first such camera of a step evaluates the rows.
        internal bool LightsReach(Camera camera)
        {
            if (!IsConfigured || !running || !RuntimeExecuted || QualityStopped || !LiberaFxFakeLights.RowsAvailable) return false;
            var engineBounds = TransformBounds(new Bounds(Vector3.zero, boundsSize), effectToWorld * drawRows);
            if (!LiberaFxDrawVisibility.InFrustum(camera, drawSort.TrueBounds(engineBounds, transform, effectToWorld, camera))) return false;
            if (!lightStale) return true;
            using var consumer = resources.AcquireConsumer();
            if (!EvaluateLights(consumer.Owner, null)) return false;
            lightStale = false;
            return true;
        }

        // The rows of the last evaluation, and their space in Unity's world.
        internal Matrix4x4 LightRows(out ComputeBuffer outputs, out int stride, out int[] slots)
        {
            outputs = work.Rows;
            stride = gpuProgram.renderStride;
            slots = gpuProgram.lightSlots;
            return effectToWorld;
        }

        // The engine lights by Core, with the newest rows that came back. Not 0: Core wants the rows of this frame, with this ticket.
        unsafe ulong PlaceLights(bool visible)
        {
            // As they were when the copy was asked for.
            var fresh = lightReadback.Consume();
            var stamp = lightReadback.stamp;
            var place = Matrix4x4.identity;
            for (var lane = 0; lane < 12; ++lane) place[lane / 4, lane % 4] = (float)stamp[lane];
            var rows = new NativeLightRows
            {
                structSize = (uint)sizeof(NativeLightRows), count = (uint)program.capacity, stride = (uint)gpuProgram.renderStride,
                unitsPerMetre = LiberaFxDrawSort.UnitsPerMetre(place), time = stamp[12]
            };
            for (var slot = 0; slot < 4; ++slot) rows.slots[slot] = (uint)gpuProgram.lightSlots[slot];
            for (var lane = 0; lane < 12; ++lane) rows.toWorld[lane] = place[lane / 4, lane % 4];
            fixed (float* values = lightReadback.rows)
            {
                rows.values = values;
                var output = lightCard.Update(LiberaFxLightCard.World(gameObject), visible, LiberaFxFakeLights.RowsAvailable, LightUnits, rows: fresh ? &rows : null, ticket: (ulong)BitConverter.DoubleToInt64Bits(stamp[13]));
                engineLights.Show(output.lights, (int)output.count);
                return output.ticket;
            }
        }

        // Tests: waits for the readbacks in flight, then places the newest rows.
        internal void FlushLightsForVerification()
        {
            AsyncGPUReadback.WaitAllRequests();
            PlaceLights(true);
        }

        void ReleaseLight()
        {
            if (fakeLights != null) LiberaFxFakeLights.Remove(fakeLights);
            fakeLights = null;
            engineLights?.Dispose();
            engineLights = null;
            lightCard?.Dispose();
            lightCard = null;
            lightReadback?.Dispose();
            lightReadback = null;
        }
    }
}
