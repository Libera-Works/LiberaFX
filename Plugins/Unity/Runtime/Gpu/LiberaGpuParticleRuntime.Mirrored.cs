using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #631: the models that mirror their mesh. All instances of a draw have one front side, so these get a draw of their own, of the same mesh
    // with its triangles turned round: a material's own Cull stays as it is. Only the GPU knows which models are mirrored. Until the first one is
    // seen Core's list looks for it now and then, and the answer comes some frames later; before that there is no second buffer, mesh or draw.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        static string warnedMirrorMesh;
        LiberaGpuKeptBuffers mirrorWork;
        ComputeBuffer mirroredInstances;
        Mesh mirroredMesh;
        LiberaFxProceduralResource modelProducer; // of a Procedural Model, whose mesh can change
        ulong mirroredRevision;
        uint mirrorTurn, mirrorModel; // mirrorModel: the configured model that an answer belongs to
        bool mirrorPending, mirrorSeen;

        // Before the list of the model's instances runs.
        void LookForMirrored()
        {
            if (!mirrorSeen && !mirrorPending && SystemInfo.supportsAsyncGPUReadback)
                LiberaGpuWork.AddMirrored(work, modelInstances, null, program.capacity, mirrorTurn++);
        }

        // After it, and after everything that wants all instances in one buffer.
        void SplitMirrored()
        {
            if (mirrorSeen)
            {
                if (!TurnMesh()) return;
                LiberaGpuWork.Clear();
                LiberaGpuWork.AddMirrored(mirrorWork, modelInstances, mirroredInstances, program.capacity, 0);
                LiberaGpuWork.Run();
            }
            else if (!mirrorPending && work.Seen != null)
            {
                mirrorPending = true;
                var asked = mirrorModel;
                AsyncGPUReadback.Request(work.Seen, request =>
                {
                    if (asked != mirrorModel) return;
                    mirrorPending = false;
                    mirrorSeen = !request.hasError && request.GetData<uint>()[0] != 0;
                });
            }
        }

        bool TurnMesh()
        {
            var revision = modelProducer?.revision ?? 0;
            if (mirroredMesh && mirroredRevision == revision) return true;
            if (!modelMesh.isReadable)
            {
                if (warnedMirrorMesh != modelMesh.name)
                    Debug.LogWarning("LIBERA FX: the model \"" + (warnedMirrorMesh = modelMesh.name) + "\" is mirrored by a GPU particle and is drawn inside out, " +
                        "because its mesh is not readable (enable Read/Write in its import settings).");
                return false;
            }
            if (mirroredMesh) LiberaFxProceduralResource.Destroy(mirroredMesh);
            mirroredMesh = UnityEngine.Object.Instantiate(modelMesh);
            mirroredMesh.name = modelMesh.name + " (mirrored)";
            mirroredMesh.hideFlags = HideFlags.HideAndDontSave;
            for (var slot = 0; slot < mirroredMesh.subMeshCount; ++slot)
            {
                var topology = mirroredMesh.GetTopology(slot);
                var corners = topology == MeshTopology.Triangles ? 3 : topology == MeshTopology.Quads ? 4 : 0;
                if (corners == 0) continue;
                var indices = mirroredMesh.GetIndices(slot, false);
                for (var at = 0; at + corners <= indices.Length; at += corners)
                    (indices[at + 1], indices[at + corners - 1]) = (indices[at + corners - 1], indices[at + 1]);
                mirroredMesh.SetIndices(indices, topology, slot, false, (int)mirroredMesh.GetBaseVertex(slot));
            }
            mirroredRevision = revision;
            mirrorWork ??= new LiberaGpuKeptBuffers();
            if (mirroredInstances != null) return true;
            mirroredInstances = new ComputeBuffer(program.capacity * LiberaGpuLayout.InstanceRows, LiberaGpuLayout.RowStride);
            mirroredInstances.SetData(new Vector4[program.capacity * LiberaGpuLayout.InstanceRows]);
            return true;
        }

        void ReleaseMirrored()
        {
            ++mirrorModel;
            mirrorPending = mirrorSeen = false;
            mirrorTurn = 0;
            mirrorWork?.Dispose();
            mirroredInstances?.Release();
            (mirrorWork, mirroredInstances, modelProducer) = (null, null, null);
            if (mirroredMesh) LiberaFxProceduralResource.Destroy(mirroredMesh);
            mirroredMesh = null;
        }
    }
}
