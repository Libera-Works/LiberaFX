using System.Text.Json;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;

namespace LiberaFx.Tests;

// The figure of the samples (#449), Editor/Assets/Samples/Humanoid.glb: what effects hold on to must be there after it is written again.
internal static partial class VertexAnimationTests
{
    private static void Humanoid(string repository)
    {
        var file = GltfFile.Load(Path.Combine(repository, "Editor", "Assets", "Samples", "Humanoid.glb"));
        var model = GltfAnimatedModel.Read(file);
        (string Name, float Seconds, int Hits)[] clips = [("Idle", 4, 0), ("Walk", 64 / 60f, 0), ("SwordSwing", 1.4f, 1), ("SwordCombo", 3, 3), ("Cast", 2.6f, 0)];
        Require(model.Clips.Select(clip => clip.Name).Order().SequenceEqual(clips.Select(clip => clip.Name).Order()), "Humanoid: clips " + string.Join(", ", model.Clips.Select(clip => clip.Name)));

        var names = file.Root.GetProperty("nodes").EnumerateArray().Select(node => node.TryGetProperty("name", out var name) ? name.GetString() : null).ToList();
        int grip = names.IndexOf("weapon_r"), tip = names.IndexOf("weapon_tip_r");
        Require(grip >= 0 && tip >= 0, "Humanoid: the bones weapon_r and weapon_tip_r");

        foreach (var (name, seconds, count) in clips)
        {
            var clip = model.Clips.Single(clip => clip.Name == name);
            Require(clip.Start == 0 && MathF.Abs(clip.End - seconds) < 1e-3f, $"Humanoid {name}: {clip.Start} to {clip.End} s");
            var hits = Hits(file, name);
            Require(hits.Length == count, $"Humanoid {name}: {hits.Length} hits");
            foreach (var hit in hits)
            {
                // A hit is a moment in which the blade is really fast, and it is as long as it always is.
                const float Step = 1 / 120f;
                Require(hit > Step && hit < clip.End - Step, $"Humanoid {name}: a hit at {hit} s");
                var now = model.At(clip, hit).Places;
                var way = (model.At(clip, hit + Step).Places[tip].Translation - model.At(clip, hit - Step).Places[tip].Translation).Length();
                Require(way / (2 * Step) > 30, $"Humanoid {name}: the tip goes {way / (2 * Step)} m/s at the hit at {hit} s");
                Require(MathF.Abs((now[tip].Translation - now[grip].Translation).Length() - 0.93f) < 0.005f, $"Humanoid {name}: the length of the blade");
            }

            var frames = VertexAnimationSampler.Sample(model, clip);
            using var baked = VertexAnimationFile.Read(VertexAnimationFile.Make(frames, new byte[32], _library), _library);
            Require(baked.Info.Frames == frames.Frames && baked.Info.Frames > 1 && !baked.Info.Pieces, $"Humanoid {name}: the baked file");

            // #463: a cut of 0.1 s is three frames at 30 a second and six at 60.
            Require(name != "SwordSwing" || VertexAnimationSampler.Sample(model, clip, 60) is { Frames: 85, FrameRate: > 59.9f and < 60.1f }, "Humanoid SwordSwing at 60 frames a second");
            // Cast ends in the pose in which it began, as Idle does, so by itself it is a loop. Off plays it once, to its last frame.
            Require(name != "Cast" || frames.Loop && VertexAnimationSampler.Sample(model, clip, loop: false) is { Loop: false } once && once.Frames == frames.Frames + 1, "Humanoid Cast with Loop off");
        }
    }

    private static float[] Hits(GltfFile file, string name)
    {
        var clip = file.Root.GetProperty("animations").EnumerateArray().Single(one => one.GetProperty("name").GetString() == name);
        return clip.TryGetProperty("extras", out var extras) && extras.TryGetProperty("hits", out JsonElement hits) ? [.. hits.EnumerateArray().Select(hit => hit.GetSingle())] : [];
    }
}
