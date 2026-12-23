using System.Numerics;
using System.Text.Json.Nodes;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;

namespace LiberaFx.Tests;

// Files with bones (#351, stage 4b): the plate on a hip and a knee. The places are worked out by hand.
internal static partial class VertexAnimationTests
{
    // The hip stands at (0, 1, 0), the knee 1 m above it, and the knee turns by 90 degrees. The mesh hangs on a node that is moved
    // far away: with bones that counts for nothing.
    internal static GltfFileTests.Maker Leg(Vector3 axis, bool shape = false, int joint = 1)
    {
        var turn = Turn(axis, 90);
        var make = Plate(path: "rotation", shape: shape, values: [0, 0, 0, 1, .. turn]);
        make.Root["animations"]![0]!["channels"]![0]!["target"]!["node"] = 3;
        make.Nodes[1]!["skin"] = 0;
        make.Nodes.Add(new JsonObject { ["name"] = "Hip", ["translation"] = new JsonArray(0, 1, 0), ["children"] = new JsonArray(3) });
        make.Nodes.Add(new JsonObject { ["name"] = "Knee", ["translation"] = new JsonArray(0, 1, 0) });
        float[] Down(float by) => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -by, 0, 1];
        make.Root["skins"] = new JsonArray(new JsonObject { ["joints"] = new JsonArray(2, 3), ["inverseBindMatrices"] = make.Floats("MAT4", 16, [.. Down(1), .. Down(2)]) });
        var attributes = make.Meshes[0]!["primitives"]![0]!["attributes"]!;
        // The first corner by the hip, the second by both, the others by the knee.
        attributes["JOINTS_0"] = make.Accessor(make.View(GltfFileTests.Shorts(0, 0, 0, 0, 0, (ushort)joint, 0, 0, (ushort)joint, 0, 0, 0, (ushort)joint, 0, 0, 0)), 5123, "VEC4", 4);
        attributes["WEIGHTS_0"] = make.Floats("VEC4", 4, 1, 0, 0, 0, .5f, .5f, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0);
        return make;
    }

    private static void Bones()
    {
        // At rest every corner is where the mesh has it. X changes its sign from the file to effect axes.
        Corners("a knee that bends to the side", Leg(Vector3.UnitZ), 0, [new(0, 0, 0), new(-1, 0, 0), new(-1, 2, 0), new(0, 2, 0)], Vector3.UnitZ);
        // About Z: (1, 2, 0) is 1 m beside the knee and goes 1 m above it; (1, 0, 0) goes to (2, 3, 0) by the knee, and stays by the hip.
        Corners("a knee that bends to the side", Leg(Vector3.UnitZ), 1, [new(0, 0, 0), new(-1.5f, 1.5f, 0), new(0, 3, 0), new(0, 2, 0)], Vector3.UnitZ);
        // About X the front of the plate looks down where the knee has it.
        Corners("a knee that bends forward", Leg(Vector3.UnitX), 1, [new(0, 0, 0), new(-1, 1, -1), new(-1, 2, 0), new(0, 2, 0)], -Vector3.UnitY);
        Fails("names joint 7, and the skin has 2", () => Frames(Leg(Vector3.UnitZ, joint: 7)));

        // A shape changes the mesh before the bones move it: 3 m to the side at the hip, 3 m up at the knee.
        var both = Leg(Vector3.UnitZ, shape: true);
        both.Meshes[0]!["weights"] = new JsonArray(1);
        Corners("a shape and bones", both, 1, [new(-3, 0, 0), new(-3, 3, 0), new(0, 6, 0), new(0, 5, 0)], Vector3.UnitZ);

        // Without weights the mesh is an ordinary part of its node, 5 m to the side, and nothing moves it.
        var bare = Leg(Vector3.UnitZ);
        bare.Meshes[0]!["primitives"]![0]!["attributes"]!.AsObject().Remove("WEIGHTS_0");
        Fails("Nothing moves", () => Frames(bare));

        // Two files of a real tool (Tools/write-animated-glb.gd): the strip of hinged plates, and the same one with a bone at every hinge.
        using var plates = Strip("WavingStrip");
        using var bones = Strip("BonesStrip");
        Require(plates.Info.Pieces && !bones.Info.Pieces && plates.Info.Frames == bones.Info.Frames && bones.Info.Vertices == 14, "the two strips: " + bones.Info);
        for (var frame = 0; frame < bones.Info.Frames; frame++)
        {
            float[] parts = plates.Pose(frame).Vertices, whole = bones.Pose(frame).Vertices;
            for (var at = 0; at < parts.Length; at += 18)
            {
                // The corner with the same UV.
                var same = Enumerable.Range(0, whole.Length / 18).Select(vertex => vertex * 18).MinBy(vertex =>
                    Vector2.Distance(new(whole[vertex + 10], whole[vertex + 11]), new(parts[at + 10], parts[at + 11])));
                var away = Vector3.Distance(new(whole[same], whole[same + 1], whole[same + 2]), new(parts[at], parts[at + 1], parts[at + 2]));
                Require(away < 1e-4f, $"the strip with bones, frame {frame}: a corner is {away} m from the plate's");
            }
        }

        static VertexAnimationFile Strip(string name)
        {
            var path = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "VertexAnimation", name + ".glb");
            var model = GltfAnimatedModel.Read(GltfFile.Read(File.ReadAllBytes(path)));
            return VertexAnimationFile.Read(VertexAnimationFile.Make(VertexAnimationSampler.Sample(model, model.Clips[0]), new byte[32], _library), _library);
        }
        static VertexAnimationFrames Frames(GltfFileTests.Maker make)
        {
            var model = GltfAnimatedModel.Read(make.Read());
            return VertexAnimationSampler.Sample(model, model.Clips[0]);
        }
        static void Corners(string name, GltfFileTests.Maker make, int end, Vector3[] wanted, Vector3 front)
        {
            var frames = Frames(make);
            Require(!frames.Pieces, name + ": every vertex is stored");
            using var file = VertexAnimationFile.Read(VertexAnimationFile.Make(frames, new byte[32], _library), _library);
            var pose = file.Pose(end * (file.Info.Frames - 1));
            Vector3 At(int vertex, int from) => new(pose.Vertices[vertex * 18 + from], pose.Vertices[vertex * 18 + from + 1], pose.Vertices[vertex * 18 + from + 2]);
            for (var corner = 0; corner < wanted.Length; corner++)
                Require(Vector3.Distance(At(corner, 0), wanted[corner]) < 1e-3f, $"{name}, corner {corner}: {At(corner, 0)} and not {wanted[corner]}");
            Require(Vector3.Distance(At(2, 3), front) < 1e-2f, $"{name}: the normal {At(2, 3)}");
        }
        static void Fails(string message, Action action)
        {
            try { action(); }
            catch (InvalidDataException exception)
            {
                Require(exception.Message.Contains(message, StringComparison.Ordinal), $"'{exception.Message}' does not say '{message}'");
                return;
            }
            throw new InvalidOperationException($"not refused: {message}");
        }
    }
}
