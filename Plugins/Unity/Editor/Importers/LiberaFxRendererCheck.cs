using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #391 (docs/design/target-renderers.md §6): says what an effect needs and a quality level of the project does not have. Every quality level
    /// can have a render pipeline asset of its own, so one that is right in the editor can be wrong in "Low". Once per effect after its import,
    /// and for all effects when a build starts, because a changed setting imports nothing again.
    /// </summary>
    internal sealed class LiberaFxRendererCheck : AssetPostprocessor, IPreprocessBuildWithReport
    {
        // As LIBERA_PACKAGE_NEEDS_* in Package.h.
        internal const uint DepthFade = 8, Decals = 16, PostProcess = 32, RenderTargets = 64;

        /// <summary>What one quality level gives an effect.</summary>
        internal struct Level
        {
            internal string Name, Renderer; // the renderer as in LiberaFxGraphics.RendererId
            internal bool DepthTexture, DecalFeature, PostProcessFeature;
        }

        // The first two sentences are the editor's (EngineFeature.* and EngineWhy.* in Editor/Assets/Translations); --engine-renderers compares them.
        private static readonly (uint Needs, string Renderer, Func<Level, bool> Works, string Text, string State)[] Rules =
        {
            (DepthFade, "urp", level => level.DepthTexture, "Soft particles (Depth Fade): Needs Depth Texture in the URP asset.", "It is off in {0}, unless the camera switches it on."),
            (Decals, "urp", level => level.DecalFeature, "Decals: The URP renderer needs the Decal feature.", "It is missing in {0}, unless the camera uses another renderer."),
            (Decals, "builtin", _ => false, "Decals: Unity's decals need URP.", "URP is not used in {0}."),
            (PostProcess, "urp", level => level.PostProcessFeature, "Post Process: The URP renderer needs the LIBERA FX Post Process feature.", "It is missing in {0}, unless the camera uses another renderer."),
            (RenderTargets, "urp", level => level.PostProcessFeature, "Render Target: The URP renderer needs the LIBERA FX Post Process feature.", "It is missing in {0}, unless the camera uses another renderer.")
        };

        public int callbackOrder => 0;

        private static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            // Not in the importer: when a project is imported for the first time, its pipeline assets can come after the effects.
            Level[] levels = null;
            foreach (var path in imported)
            {
                if (!path.EndsWith(".lfxp", StringComparison.OrdinalIgnoreCase) || !(AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(path) is { } effect)) continue;
                var problems = Problems(effect.PackageBytes, levels ??= LevelsOf(InstalledPlatforms()));
                if (problems.Count != 0) Debug.LogWarning("LIBERA FX: " + path + ": " + string.Join(" ", problems), effect);
            }
            if (levels != null) WarnOfPipeline(levels);
        }

        public void OnPreprocessBuild(BuildReport report)
        {
            var levels = LevelsOf(new[] { NamedBuildTarget.FromBuildTargetGroup(report.summary.platformGroup) });
            WarnOfPipeline(levels);
            var text = ForBuild(levels, AssetDatabase.FindAssets("t:" + nameof(LiberaFxEffectAsset)).Select(AssetDatabase.GUIDToAssetPath).Distinct());
            if (text.Length != 0) Debug.LogWarning(text);
        }

        // Once for an import or a build, however many effects it has; the effects themselves say it in Play Mode and in the game.
        private static void WarnOfPipeline(IReadOnlyList<Level> levels)
        {
            if (levels.Any(level => level.Renderer == LiberaFxGraphics.HighDefinition)) Debug.LogWarning(LiberaFxGraphics.NoHighDefinition);
        }

        /// <summary>One text for all effects: each problem with the effects that have it.</summary>
        internal static string ForBuild(IReadOnlyList<Level> levels, IEnumerable<string> paths)
        {
            var found = new SortedDictionary<string, List<string>>(StringComparer.Ordinal);
            foreach (var path in paths)
            {
                if (!(AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(path) is { } effect)) continue;
                foreach (var problem in Problems(effect.PackageBytes, levels))
                    (found.TryGetValue(problem, out var list) ? list : found[problem] = new List<string>()).Add(path);
            }
            if (found.Count == 0) return "";
            var text = new StringBuilder("LIBERA FX: some effects of this project need a setting that a quality level of this build does not have.");
            foreach (var (problem, effects) in found) text.Append('\n').Append(problem).Append(" Effects: ").Append(string.Join(", ", effects));
            return text.ToString();
        }

        /// <summary>What the package needs and a level does not have, one text for each setting with the names of the levels.</summary>
        internal static List<string> Problems(byte[] package, IReadOnlyList<Level> levels)
        {
            var problems = new List<string>();
            var needs = new Dictionary<string, uint>(StringComparer.Ordinal);
            foreach (var level in levels)
                if (!needs.ContainsKey(level.Renderer)) needs[level.Renderer] = LiberaFxPackage.ReadNeeds(package, level.Renderer);
            foreach (var rule in Rules)
            {
                var names = levels.Where(level => level.Renderer == rule.Renderer && (needs[level.Renderer] & rule.Needs) != 0 && !rule.Works(level))
                    .Select(level => level.Name).ToArray();
                if (names.Length == 0) continue;
                var list = names.Length == 1 ? "the quality level " + names[0]
                    : "the quality levels " + string.Join(", ", names.Take(names.Length - 1)) + " and " + names[names.Length - 1];
                problems.Add(rule.Text + " " + string.Format(rule.State, list));
            }
            return problems;
        }

        private static IEnumerable<NamedBuildTarget> InstalledPlatforms() =>
            ((BuildTarget[])Enum.GetValues(typeof(BuildTarget)))
                .Select(target => (target, group: BuildPipeline.GetBuildTargetGroup(target)))
                .Where(item => item.group != BuildTargetGroup.Unknown && BuildPipeline.IsBuildTargetSupported(item.group, item.target))
                .Select(item => NamedBuildTarget.FromBuildTargetGroup(item.group)).Distinct();

        /// <summary>The quality levels that one of the platforms uses.</summary>
        internal static Level[] LevelsOf(IEnumerable<NamedBuildTarget> platforms)
        {
            var names = QualitySettings.names;
            return platforms.SelectMany(platform => QualitySettings.GetActiveQualityLevelsForPlatform(platform.TargetName)).Distinct().OrderBy(index => index)
                .Select(index => Read(names[index], QualitySettings.GetRenderPipelineAssetAt(index) ?? GraphicsSettings.defaultRenderPipeline)).ToArray();
        }

        /// <summary>The saved values of the pipeline asset, so that the plugin also works in a project without URP.</summary>
        internal static Level Read(string name, RenderPipelineAsset pipeline)
        {
            var level = new Level { Name = name, Renderer = LiberaFxGraphics.RendererIdOf(pipeline) };
            if (level.Renderer != "urp") return level;
            using var asset = new SerializedObject(pipeline);
            level.DepthTexture = asset.FindProperty("m_RequireDepthTexture") is { boolValue: true };
            var renderers = asset.FindProperty("m_RendererDataList");
            var used = asset.FindProperty("m_DefaultRendererIndex")?.intValue ?? 0;
            if (renderers == null || used < 0 || used >= renderers.arraySize || !renderers.GetArrayElementAtIndex(used).objectReferenceValue) return level;
            using var renderer = new SerializedObject(renderers.GetArrayElementAtIndex(used).objectReferenceValue);
            var features = renderer.FindProperty("m_RendererFeatures");
            for (var index = 0; features != null && index < features.arraySize; ++index)
            {
                var feature = features.GetArrayElementAtIndex(index).objectReferenceValue;
                if (!feature) continue;
                using var values = new SerializedObject(feature);
                if (values.FindProperty("m_Active") is { boolValue: false }) continue;
                level.DecalFeature |= feature.GetType().Name == "DecalRendererFeature";
                level.PostProcessFeature |= feature.GetType().Name == "LiberaFxPostProcessFeature";
            }
            return level;
        }
    }
}
