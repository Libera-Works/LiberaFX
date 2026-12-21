using System.Text;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #128 limits and costs (docs/site/limits-and-costs.md): every playing LiberaFxSpawnableComponent with its CPU time,
    // particles, memory and the counters that are not zero, each with the limit that caused it; the GPU particle
    // runtimes with their capacity; and the limit registry. Window > LIBERA FX > Statistics.
    internal sealed class LiberaFxStatisticsWindow : EditorWindow
    {
        private Vector2 scroll;
        private bool showLimits;
        private double nextRefresh;
        private string text = "";

        [MenuItem("Window/LIBERA FX/Statistics")]
        private static void Open() => GetWindow<LiberaFxStatisticsWindow>("LIBERA FX Statistics");

        private void Update()
        {
            if (EditorApplication.timeSinceStartup < nextRefresh) return;
            nextRefresh = EditorApplication.timeSinceStartup + 0.5;
            text = Describe();
            Repaint();
        }

        private void OnGUI()
        {
            scroll = EditorGUILayout.BeginScrollView(scroll);
            EditorGUILayout.HelpBox("Enter Play Mode to measure. CPU time is the runtime's advance; GPU time per effect is not measured " +
                "(use the Unity Profiler's GPU module).", MessageType.None);
            EditorGUILayout.SelectableLabel(text, EditorStyles.textArea, GUILayout.ExpandHeight(true), GUILayout.MinHeight(200));
            showLimits = EditorGUILayout.Foldout(showLimits, "Limits");
            if (showLimits)
                foreach (var limit in LiberaFxLimits.All())
                    EditorGUILayout.LabelField($"{limit.Id} ({limit.LimitClass})", $"{limit.Title}: {limit.Value}");
            EditorGUILayout.EndScrollView();
        }

        private static string Describe()
        {
            if (!Application.isPlaying) return "Not playing.";
            var builder = new StringBuilder();
            foreach (var component in Object.FindObjectsByType<LiberaFxSpawnableComponent>(FindObjectsSortMode.None))
            {
                var stats = component.GetEffectStatistics();
                if (stats == null) continue;
                builder.AppendLine($"{component.name}: CPU {stats.CpuMsLast:0.000} ms (max {stats.CpuMsMax:0.000}), " +
                    $"particles {stats.CpuParticles}/{stats.CpuCapacity}, {stats.CpuBytes / 1024.0:0.0} KiB, {stats.Systems} systems");
                foreach (var reason in stats.Unmerged) builder.AppendLine("    not merged: " + reason);
                foreach (var counter in stats.Counters)
                {
                    if (counter.Value == 0) continue;
                    var cite = counter.Limit.Length == 0 ? "" : $" [limit {counter.Limit}: {counter.LimitClass}]";
                    builder.AppendLine($"    {counter.Id} {counter.Value}{cite}");
                }
            }
            foreach (var gpu in Object.FindObjectsByType<LiberaGpuParticleRuntime>(FindObjectsSortMode.None))
                builder.AppendLine($"{gpu.name}: GPU particle slots {gpu.Capacity}");
            return builder.Length == 0 ? "No LIBERA FX effect is playing." : builder.ToString();
        }
    }
}
