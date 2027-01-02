using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>#390: a server without graphics (-nographics, a dedicated server build). Effects advance, end and send their
    /// Signals there; nothing is made to be drawn and nothing runs on the GPU. The device is asked once, the first time that an
    /// effect plays: Play is on the main thread, where Unity allows the question, so read this from what Play reaches only.</summary>
    internal static class LiberaFxGraphics
    {
        internal static readonly bool Missing = SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null;

        /// <summary>Nothing of an effect is drawn and nothing runs on the GPU, but it plays on and sends its Signals: a server without graphics,
        /// or the High Definition Render Pipeline, which is out of scope (user, 2027-01-02). Asked at Play, for the whole play.</summary>
        internal static bool DrawsNothing => Missing || RendererId() == HighDefinition;

        internal const string HighDefinition = "HDRenderPipelineAsset"; // the type, as RendererIdOf names it
        internal const string NoHighDefinition = "LiberaFx: the High Definition Render Pipeline (HDRP) is not supported, so effects are not drawn. " +
            "Use the Universal Render Pipeline or the built-in pipeline.";
        private static bool toldOfPipeline;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        private static void StartSession() => toldOfPipeline = false; // Play Mode without a domain reload

        /// <summary>Says once in a session why nothing is seen.</summary>
        internal static void WarnOfPipeline()
        {
            if (toldOfPipeline || Missing || RendererId() != HighDefinition) return;
            toldOfPipeline = true;
            Debug.LogWarning(NoHighDefinition);
        }

        // A server plays the same effect again and again: each package is told of once.
        private static readonly HashSet<string> told = new HashSet<string>(StringComparer.Ordinal);

        private static RenderPipelineAsset lastPipeline;
        private static string lastRenderer;
        internal static string RendererForVerification; // null: the pipeline in use

        /// <summary>#391 (docs/design/target-renderers.md §12): the renderer in use, by its id in the engine definition
        /// (Unity.json). Another pipeline gives the name of its type, which Core then warns of. A quality level or a script can
        /// change it at any time, and no event of Unity tells every change, so it is looked at each time.</summary>
        internal static string RendererId()
        {
            if (RendererForVerification != null) return RendererForVerification;
            var pipeline = GraphicsSettings.currentRenderPipeline;
            if (lastRenderer != null && ReferenceEquals(pipeline, lastPipeline)) return lastRenderer;
            lastPipeline = pipeline;
            return lastRenderer = RendererIdOf(pipeline);
        }

        internal static string RendererIdOf(RenderPipelineAsset pipeline)
        {
            var type = pipeline ? pipeline.GetType().Name : null;
            return type == null ? "builtin" : type == "UniversalRenderPipelineAsset" ? "urp" : type;
        }

        /// <summary>Says to the host which renderer draws, so that Core knows what is off at its Feature Level. Before every
        /// advance: the host passes on only a change. Warns once for each package when it does not know this renderer.</summary>
        internal static NativeResult ReportRenderer(NativeSpawnableHost host, LiberaFxEffectAsset package, UnityEngine.Object owner,
            out bool changed)
        {
            changed = false;
            if (DrawsNothing) return NativeResult.Ok;
            var result = host.SetRenderer(RendererId(), out changed);
            if (result != NativeResult.Ok || !changed) return result;
            if (host.GetRendererWarning(out var warning) == NativeResult.Ok && warning.Length != 0 && package.TellOnce(warning))
                Debug.LogWarning("LiberaFx: " + package.name + ": " + warning, owner);
            return NativeResult.Ok;
        }

        /// <summary>Warns, without graphics, when the CPU side of this effect reads values that come back from the GPU.</summary>
        internal static void WarnOfEmptyValues(NativeSpawnableHost host, UnityEngine.Object package, UnityEngine.Object owner)
        {
            if (!Missing || !told.Add(package.name)) return;
            if (host.GetNoGraphicsWarning(out var warning) == NativeResult.Ok && warning.Length != 0)
                Debug.LogWarning("LiberaFx: " + package.name + ": " + warning, owner);
        }
    }
}
