using System;
using System.IO;
using System.Linq;
using LiberaFx.Unity;
using UnityEditor;
using UnityEditor.Build;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #391 (docs/design/target-renderers.md §6): the warning when a quality level does not have what an effect needs, after an import and for a
    /// build. Made levels first, then the saved URP assets of the visual checks as quality levels of the project.
    /// Fixtures: needs-*.lfxp of CommentImageSmokeTests --draw-order-fixtures; LIBERAFX_DRAW_ORDER_FIXTURES. Batch.
    /// </summary>
    public static class LiberaRendererCheckVerification
    {
        const string Root = "Assets/LiberaRendererCheck";

        public static void Run()
        {
            var fixtures = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            var code = 0;
            var pipeline = GraphicsSettings.defaultRenderPipeline;
            var quality = QualitySettings.renderPipeline;
            byte[] Package(string name) => File.ReadAllBytes(Path.Combine(fixtures, "needs-" + name + ".lfxp"));
            try
            {
                var levels = new[]
                {
                    new LiberaFxRendererCheck.Level { Name = "Low", Renderer = "urp" },
                    new LiberaFxRendererCheck.Level { Name = "Medium", Renderer = "urp", DepthTexture = true },
                    new LiberaFxRendererCheck.Level { Name = "High", Renderer = "urp", DepthTexture = true, DecalFeature = true, PostProcessFeature = true },
                    new LiberaFxRendererCheck.Level { Name = "Old", Renderer = "builtin" }
                };
                Same("soft", "Soft particles (Depth Fade): Needs Depth Texture in the URP asset. It is off in the quality level Low, unless the camera switches it on.");
                Same("decal", "Decals: The URP renderer needs the Decal feature. It is missing in the quality levels Low and Medium, unless the camera uses another renderer.",
                    "Decals: Unity's decals need URP. URP is not used in the quality level Old.");
                Same("screen", "Post Process Screen: The URP renderer needs the LIBERA FX Post Process feature. It is missing in the quality levels Low and Medium, unless the camera uses another renderer.");
                Same("target", "Render Target: The URP renderer needs the LIBERA FX Post Process feature. It is missing in the quality levels Low and Medium, unless the camera uses another renderer.");
                Same("plain");
                void Same(string name, params string[] wanted)
                {
                    var found = LiberaFxRendererCheck.Problems(Package(name), levels);
                    Require(found.SequenceEqual(wanted), name + ": " + string.Join(" | ", found));
                }

                var visual = LiberaVisualScene.CreateUrp(out var note);
                Require(visual, note);
                var saved = LiberaFxRendererCheck.Read("Saved", visual);
                Require(saved.Renderer == "urp" && saved.DepthTexture && saved.DecalFeature && !saved.PostProcessFeature, "The URP asset with Decal is read: " + note);
                var post = LiberaVisualScene.CreateUrpWithPostProcess(out note);
                Require(post, note);
                var made = LiberaFxRendererCheck.Read("Made", post);
                Require(made.PostProcessFeature && !made.DecalFeature && !made.DepthTexture, "The URP asset with the Post Process feature is read: " + note);

                // The project's own levels: this one has the Decal feature and no Post Process feature.
                LiberaVisualScene.UsePipeline(visual);
                var name = QualitySettings.names[QualitySettings.GetQualityLevel()];
                var own = LiberaFxRendererCheck.LevelsOf(new[] { NamedBuildTarget.Standalone });
                Require(own.Any(level => level.Name == name && level.DecalFeature), "The level in use is among those of the platform.");
                AssetDatabase.DeleteAsset(Root);
                Directory.CreateDirectory(Root);
                File.WriteAllBytes(Root + "/Screen.lfxp", Package("screen"));
                File.WriteAllBytes(Root + "/Plain.lfxp", Package("plain"));
                var said = "";
                void Listen(string text, string _, LogType type) { if (type == LogType.Warning) said += text + "\n"; }
                Application.logMessageReceived += Listen;
                try { AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport); }
                finally { Application.logMessageReceived -= Listen; }
                Require(said.Contains("LIBERA FX: " + Root + "/Screen.lfxp: Post Process Screen: ") && said.Contains(name) && !said.Contains("Plain.lfxp"), "The import says: " + said);
                var build = LiberaFxRendererCheck.ForBuild(own, new[] { Root + "/Screen.lfxp", Root + "/Plain.lfxp" });
                Require(build.Contains("Effects: " + Root + "/Screen.lfxp") && !build.Contains("Plain"), "A build says: " + build);
                Require(LiberaFxRendererCheck.ForBuild(own, new[] { Root + "/Plain.lfxp" }).Length == 0, "Nothing to say for an effect without needs.");
                Debug.Log("LIBERA renderer check verification passed.");
            }
            catch (Exception error)
            {
                Debug.LogException(error);
                code = 1;
            }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = pipeline;
                QualitySettings.renderPipeline = quality;
                AssetDatabase.DeleteAsset(Root);
            }
            LiberaVerification.End(code);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException("Renderer check: " + message);
        }
    }
}
