using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #258 per-view LOD Fade of GPU ribbons (docs/design/quality-lod.md §8.2.8). A ribbon is built once per step for
    // every camera; its Render Graph rewrites the built points. While the cameras that draw it see different LOD Fades,
    // each further group of cameras gets a copy of the built points evaluated with its value, and a camera's draw binds
    // its group's copy (group 0: the ribbon's own points). Trail history and the topology build run once.
    internal sealed partial class LiberaGpuTopology
    {
        readonly List<GraphicsBuffer> fadePoints = new List<GraphicsBuffer>();
        readonly List<Vector4> fadeValues = new List<Vector4>();
        readonly List<Camera> fadeCameras = new List<Camera>();
        Transform fadeOwner;

        /// <summary>
        /// The LOD Fade of each further group of cameras this step (group 0's is LodFade); owner: the scope owner. #285
        /// cameras: a ribbon split per camera, each further group's camera (its copy's Render Graph runs with that view).
        /// </summary>
        internal void SetFadeGroups(IReadOnlyList<Vector4> further, Transform owner, IReadOnlyList<Camera> cameras = null)
        {
            fadeValues.Clear();
            if (further != null) fadeValues.AddRange(further);
            fadeCameras.Clear();
            if (cameras != null) fadeCameras.AddRange(cameras);
            fadeOwner = owner;
        }

        void RunFadeVariants(uint pointCapacity, float time, int qualityTier, Camera camera, Matrix4x4 effectToWorld)
        {
            var wanted = renderPass == null ? 0 : fadeValues.Count;
            while (fadePoints.Count > wanted)
            {
                fadePoints[fadePoints.Count - 1].Release();
                fadePoints.RemoveAt(fadePoints.Count - 1);
            }
            for (var index = 0; index < wanted; ++index)
            {
                if (fadePoints.Count <= index)
                    fadePoints.Add(new GraphicsBuffer(GraphicsBuffer.Target.Structured | GraphicsBuffer.Target.CopyDestination,
                        points.count, points.stride));
                Graphics.CopyBuffer(points, fadePoints[index]);
                var view = index < fadeCameras.Count && fadeCameras[index] ? fadeCameras[index] : camera;
                renderPass.Run(fadePoints[index], counters, pointCapacity, time, qualityTier, view, effectToWorld, fadeValues[index]);
            }
        }

        GraphicsBuffer PointsFor(Camera camera)
        {
            if (fadePoints.Count == 0 || !camera) return points;
            var group = LiberaFxLodViews.GroupOf(camera, Sort, fadeOwner);
            return group > 0 && group <= fadePoints.Count ? fadePoints[group - 1] : points;
        }

        void ReleaseFadeVariants()
        {
            foreach (var buffer in fadePoints) buffer.Release();
            fadePoints.Clear();
        }
    }
}
