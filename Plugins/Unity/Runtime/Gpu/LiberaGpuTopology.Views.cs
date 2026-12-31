using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #285 per-camera evaluation of GPU ribbons (docs/design/camera-views.md, "Per-view evaluation"). A ribbon is built once
    // per step for every camera (Trail history and the topology run once) and its strip faces each camera in the vertex
    // shader; its Render Graph rewrites the built points. When that graph reads the camera, each further camera that draws
    // the ribbon gets a copy of the built points evaluated with its view, and its draw binds its copy (the first camera:
    // the ribbon's own points).
    internal sealed partial class LiberaGpuTopology
    {
        readonly List<GraphicsBuffer> viewPoints = new List<GraphicsBuffer>();
        readonly List<Camera> furtherCameras = new List<Camera>();
        Transform viewOwner;

        /// <summary>The further cameras that draw the ribbon this step; owner: the scope owner.</summary>
        internal void SetFurtherCameras(IReadOnlyList<Camera> cameras, Transform owner)
        {
            furtherCameras.Clear();
            furtherCameras.AddRange(cameras);
            viewOwner = owner;
        }

        void RunFurtherViews(uint pointCapacity, float time, int qualityTier, in LiberaScopeShaderValues scope, Camera camera, Matrix4x4 effectToWorld)
        {
            var wanted = renderPass == null ? 0 : furtherCameras.Count;
            while (viewPoints.Count > wanted)
            {
                viewPoints[viewPoints.Count - 1].Release();
                viewPoints.RemoveAt(viewPoints.Count - 1);
            }
            for (var index = 0; index < wanted; ++index)
            {
                if (viewPoints.Count <= index)
                    viewPoints.Add(new GraphicsBuffer(GraphicsBuffer.Target.Structured | GraphicsBuffer.Target.CopyDestination,
                        points.count, points.stride));
                Graphics.CopyBuffer(points, viewPoints[index]);
                renderPass.Run(viewPoints[index], counters, pointCapacity, draw.CurvePieces, time, qualityTier, scope,
                    furtherCameras[index] ? furtherCameras[index] : camera, effectToWorld);
            }
        }

        GraphicsBuffer PointsFor(Camera camera)
        {
            if (viewPoints.Count == 0 || !camera) return points;
            var group = LiberaFxLodViews.GroupOf(camera, Sort, viewOwner);
            return group > 0 && group <= viewPoints.Count ? viewPoints[group - 1] : points;
        }

        void ReleaseFurtherViews()
        {
            foreach (var buffer in viewPoints) buffer.Release();
            viewPoints.Clear();
        }
    }
}
