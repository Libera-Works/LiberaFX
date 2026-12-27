using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // What a GPU system has ready when its own camera callback draws it.
    internal enum LiberaGpuStagedState
    {
        None, // nothing decided for this camera
        Alone, // its callback does everything itself
        Skipped, // this camera does not draw the particles
        Ready // the instances of this camera are written
    }

    // The per-camera work of one GPU system before its draw, in stages. Each stage reads what the stage before wrote.
    internal interface ILiberaGpuStagedDraw
    {
        // The Render Graph for camera. Alone for a renderer that has a chain of its own (a metaball), and for one that draws
        // into a Render Texture slot when slot is false, or into the scene when it is true.
        LiberaGpuStagedState EvaluateStage(Camera camera, Vector3 emitterPosition, bool slot);
        // Adds its sort, instances and material parameters to the list that LiberaGpuWork makes for all systems together: all sorts, then all
        // instances, then all parameters. In rough timings, taking turns pass by pass was not faster, so the passes of one sort stay together.
        void AddStage();
        // After that list has run.
        void FinishStage();
    }

    // #336 (docs/design/gpu-small-systems.md): a system's Render Graph, sort passes and instances wait for each other. Done one
    // system after the other, the GPU runs empty at each of those waits. The first system that a camera calls does the stages of
    // every system that draws for it: all Render Graphs, then all sorts, then all instances. Every system still draws in
    // its own callback, so the order of the draws stays the same.
    internal static class LiberaGpuDrawStages
    {
        static readonly List<LiberaGpuBillboardSubmission> all = new();
        static readonly List<LiberaGpuBillboardSubmission> group = new();

        /// <summary>Comparisons only: false does one system after the other. The results are the same, bit for bit.</summary>
        internal static bool Enabled { get; set; } = true;
        /// <summary>Groups of systems that shared their stages, and the systems in them.</summary>
        internal static ulong Groups { get; private set; }
        internal static ulong Systems { get; private set; }

        internal static void Add(LiberaGpuBillboardSubmission submission) => all.Add(submission);
        internal static void Remove(LiberaGpuBillboardSubmission submission) => all.Remove(submission);

        // Before first draws for camera, which it accepts.
        internal static void Run(LiberaGpuBillboardSubmission first, Camera camera)
        {
            if (!Enabled || all.Count < 2) return;
            group.Clear(); // an exception may have left some
            foreach (var submission in all)
                if (submission == first || submission.Accepts(camera)) group.Add(submission);
            Run(camera, false);
        }

        // Before the draws of one Render Texture slot are prepared for camera.
        internal static void RunSlot(List<LiberaFxRenderTargetDraw> draws, Camera camera)
        {
            if (!Enabled || draws.Count < 2) return;
            group.Clear();
            foreach (var draw in draws)
            {
                var submission = draw.GpuSystem(camera);
                if (submission != null && submission.Accepts(camera)) group.Add(submission);
            }
            Run(camera, true);
        }

        static void Run(Camera camera, bool slot)
        {
            if (group.Count < 2)
            {
                group.Clear();
                return;
            }
            var ready = 0;
            LiberaGpuWork.Clear(); // an exception may have left some
            foreach (var submission in group) submission.Evaluate(camera, slot);
            foreach (var submission in group)
            {
                if (submission.Staged != LiberaGpuStagedState.Ready) continue;
                ++ready;
                submission.AddWork();
            }
            try { LiberaGpuWork.Run(); }
            catch (System.Exception)
            {
                foreach (var submission in group) submission.WorkFailed();
            }
            foreach (var submission in group) submission.FinishWork();
            if (ready > 1)
            {
                ++Groups;
                Systems += (ulong)ready;
            }
            group.Clear();
        }
    }
}
