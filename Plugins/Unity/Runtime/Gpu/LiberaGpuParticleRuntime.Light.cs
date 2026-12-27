using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #150 GPU Light Renderer ("builtin:light", docs/site/light-renderer.md). A fake light never leaves the GPU: a camera whose
    // view the card's box reaches has the Render Graph evaluated once a step, and LiberaFxFakeLights makes lights of the rows.
    // Engine lights are objects of the scene: the rows are read back as for a GPU Decal Renderer (a ring of 3 that never waits),
    // Core chooses among them, and the lights follow the particles 2-3 frames late.
    public sealed partial class LiberaGpuParticleRuntime
    {
        // One read-back on its way. Kept, with its callback: a step allocates nothing (#388).
        sealed class LightReadback
        {
            readonly LiberaGpuParticleRuntime owner;
            readonly Action<AsyncGPUReadbackRequest> received;
            Matrix4x4 place;
            double time;
            ulong ticket;
            internal bool Busy { get; private set; }

            internal LightReadback(LiberaGpuParticleRuntime owner)
            {
                this.owner = owner;
                received = Received;
            }

            internal void Request(ulong forTicket)
            {
                Busy = true;
                place = owner.effectToWorld;
                time = owner.elapsed;
                ticket = forTicket;
                AsyncGPUReadback.Request(owner.work.Rows, received);
            }

            void Received(AsyncGPUReadbackRequest request)
            {
                Busy = false;
                if (Array.IndexOf(owner.lightReadbacks, this) < 0 || request.hasError) return; // of a card that is gone
                var data = request.GetData<float>();
                if (owner.lightRows.Length != data.Length) owner.lightRows = new float[data.Length];
                data.CopyTo(owner.lightRows);
                owner.lightPlace = place;
                owner.lightTime = time;
                owner.lightTicket = ticket;
                owner.lightFresh = true;
            }
        }

        LightReadback[] lightReadbacks = Array.Empty<LightReadback>();
        LiberaFxFakeLights.Rows fakeLights;
        LiberaFxEngineLights engineLights;
        LiberaFxLightCard lightCard;
        float[] lightRows = Array.Empty<float>();
        bool lightFresh, lightStale;
        ulong lightTicket;
        double lightTime;
        Matrix4x4 lightPlace = Matrix4x4.identity;

        internal int LightCapacity => program.capacity;
        internal float LightUnits => LiberaFxDrawSort.UnitsPerMetre(effectToWorld);
        internal LiberaFxEngineLights EngineLightObjects => engineLights;
        internal int LightEvaluations { get; private set; }

        internal void ConfigureLight(string nodeId, LiberaFxDrawSort sort)
        {
            if (!IsConfigured || !gpuProgram.IsLight || !gpuProgram.HasRenderGraph) throw new InvalidOperationException("Configure a GPU light program first.");
            ReleaseLight();
            lightStale = true;
            lightCard = new LiberaFxLightCard(gpuProgram.EngineLights, gpuProgram.LightMaximum);
            engineLights = new LiberaFxEngineLights(transform, nodeId);
            lightReadbacks = new LightReadback[DecalReadbackRing];
            for (var index = 0; index < lightReadbacks.Length; ++index) lightReadbacks[index] = new LightReadback(this);
            if (!gpuProgram.EngineLights) fakeLights = LiberaFxFakeLights.Add(this, sort);
        }

        // After a simulation step. Fake lights wait for a camera that sees them.
        void StepLights(LiberaGpuParticleResources state, Camera camera)
        {
            if (engineLights == null) return;
            lightStale = true;
            var ticket = PlaceLights(LiberaFxLodViews.DrawnAnywhere(drawSort, transform));
            if (ticket == 0 || !SystemInfo.supportsAsyncGPUReadback) return;
            foreach (var readback in lightReadbacks)
            {
                if (readback.Busy) continue;
                if (EvaluateLights(state, camera)) readback.Request(ticket);
                return;
            }
        }

        bool EvaluateLights(LiberaGpuParticleResources state, Camera camera)
        {
            LiberaFxLodViews.WarnDecalCameras(gpuProgram.LightViewDependent, drawSort, transform); // #285: one camera, as a decal
            var view = LiberaFxRenderViewFilter.CameraFor(drawSort.renderView, camera ? camera : Camera.main);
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
            var rows = new NativeLightRows
            {
                structSize = (uint)sizeof(NativeLightRows), count = (uint)Math.Min(program.capacity, lightRows.Length / gpuProgram.renderStride), stride = (uint)gpuProgram.renderStride,
                unitsPerMetre = LiberaFxDrawSort.UnitsPerMetre(lightPlace), time = lightTime
            };
            for (var slot = 0; slot < 4; ++slot) rows.slots[slot] = (uint)gpuProgram.lightSlots[slot];
            for (var lane = 0; lane < 12; ++lane) rows.toWorld[lane] = lightPlace[lane / 4, lane % 4];
            fixed (float* values = lightRows)
            {
                rows.values = values;
                var output = lightCard.Update(visible, LiberaFxFakeLights.RowsAvailable, LightUnits, rows: lightFresh ? &rows : null, ticket: lightTicket);
                lightFresh = false;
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
            lightReadbacks = Array.Empty<LightReadback>();
            lightFresh = false;
        }
    }
}
