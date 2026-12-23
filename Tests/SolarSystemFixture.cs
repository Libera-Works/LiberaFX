using LiberaFx.Models.Graph;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Project;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Samples;


/// <summary>#230: the solar system the sample had before #368, in centimetres and with engine models. The matrix tests check its motion against the analytic one.</summary>
internal static class SolarSystemFixture
{
    public const string SphereAsset = "/Engine/BasicShapes/Sphere.Sphere";
    public const string CubeAsset = "/Engine/BasicShapes/Cube.Cube";

    public static Task SaveAsync(Stream stream) =>
        SaveSnapshotAsync(stream, Create(), "Solar system: Transform nodes with a Parent");

    private static async Task SaveSnapshotAsync(Stream stream, GraphSnapshot snapshot, string description)
    {
        var historyId = Guid.NewGuid();
        var document = new LiberaFxProjectDocument
        {
            Nodes = snapshot.Nodes.Select(node => new LiberaFxProjectNode(node.Id, node.Name,
                node.Kind.ToString(), node.X, node.Y, ChildGraph: node.ChildGraph, Parameters: node.Parameters)).ToList(),
            Connections = snapshot.Connections.Select(connection => new LiberaFxProjectConnection(
                connection.SourceNodeId, connection.TargetNodeId, connection.TargetPortId, connection.SourcePortId)).ToList(),
            History = new(historyId, historyId, Guid.NewGuid(), 1,
                [new(historyId, null, null, description, "Main", false, snapshot)])
        };
        await JsonSerializer.SerializeAsync(stream, document, new JsonSerializerOptions
        {
            WriteIndented = true,
            Converters = { new JsonStringEnumConverter() }
        });
    }

    /// <summary>Degrees per second of an orbit or spin given in radians per second (the motion is kept exactly).</summary>
    public static double DegreesPerSecond(double radiansPerSecond) => radiansPerSecond * 180 / Math.PI;

    /// <summary>
    /// #230: every frame is a Transform node (Parent + Position / Rotation in degrees / Scale), the way a designer
    /// builds it: Sun root → orbit (rotates with time) → frame (moved out by the radius) → body (spin and size).
    /// One block of nodes per body (#358). Moon parents to Earth's frame, so it follows Earth's orbit but not Earth's spin.
    /// </summary>
    public static GraphSnapshot Create()
    {
        var graph = new MatrixGraphAuthoring();
        graph.Block("Sun and clock", "Every body turns with this clock and stands in the space of the Sun root.\nどの星もこの時計で回り、Sun root の空間に置かれます。");
        var time = graph.Node("Time", "Solar clock (seconds)");
        var root = graph.Node("Transform", "Sun root",
            ("position", "vector3", new double[] { 80, -40, 30 }), ("rotation", "vector3", new[] { 0, 0, DegreesPerSecond(0.25) }));
        Draw("Sun", Body("Sun", root, 0, 0.75), [1, 0.65, 0.08, 1], SphereAsset);

        Planet("Mercury", 170, 1.6, 0.18, [0.6, 0.5, 0.4, 1], 1.1);
        Planet("Venus", 270, 1.05, 0.28, [1, 0.8, 0.35, 1], -0.35);
        var earth = Planet("Earth", 400, 0.65, 0.35, [0.1, 0.4, 1, 1], 2.4);
        Planet("Mars", 600, 0.4, 0.28, [1, 0.15, 0.06, 1], 1.8);
        // Moon parents to Earth's frame (not its spinning body), so Earth's spin does not carry the Moon.
        graph.Block("Moon", "Its parent is the frame of the Earth: it goes with the Earth, but does not spin with it.\n親は地球の frame です。地球について動きますが、地球の自転では回りません。");
        var moonFrame = Frame("Moon", earth, 100, 2.0);
        Draw("Moon", Body("Moon", moonFrame, 0.3, 0.13), [0.8, 0.85, 0.9, 1], SphereAsset);
        return LiberaFx.Services.Project.SnapshotLayout.ArrangeAll(graph.Snapshot);

        // Orbit (rotates the parent's space with time) → frame (moved out by the radius).
        MatrixGraphAuthoring.Output Frame(string name, MatrixGraphAuthoring.Output parent, double radius, double speed)
        {
            var orbit = graph.Node("Transform", $"{name} orbit");
            graph.Connect(parent, orbit, "parent");
            graph.Connect(Spin($"{name} orbit", speed), orbit, "rotation");
            var frame = graph.Node("Transform", $"{name} frame", ("position", "vector3", new[] { radius, 0, 0 }));
            graph.Connect(orbit, frame, "parent");
            return frame;
        }

        MatrixGraphAuthoring.Output Planet(string name, double radius, double speed, double size, double[] color, double spin)
        {
            graph.Block(name, name == "Earth" ? "Orbit, frame, spin, body. The yellow marker rides on the spin and shows it.\n公転、軌道上の場所、自転、本体の順です。黄色い目印で自転が見えます。"
                : "Orbit, frame (moved out by the radius), body (spin and size).\n公転、軌道上の場所（半径だけ外へ）、本体（自転と大きさ）の順です。");
            var frame = Frame(name, root, radius, speed);
            if (name != "Earth")
            {
                Draw(name, Body(name, frame, spin, size), color, SphereAsset);
            }
            else
            {
                // Earth's spin is one Transform; the body (its size) and a yellow marker both ride on it, so the spin shows.
                var spinning = graph.Node("Transform", "Earth spin");
                graph.Connect(frame, spinning, "parent");
                graph.Connect(Spin("Earth spin", spin), spinning, "rotation");
                Draw(name, Body(name, spinning, 0, size), color, SphereAsset);
                var marker = graph.Node("Transform", "Earth spin marker", ("position", "vector3", new double[] { 28, 0, 12 }),
                    ("scale", "vector3", new[] { 0.12, 0.06, 0.08 }));
                graph.Connect(spinning, marker, "parent");
                Draw("Earth spin marker", marker, [1, 1, 0.1, 1], CubeAsset);
            }
            return frame;
        }

        // The drawn body: spins about Z with time and has its size; its parent is the body's frame.
        MatrixGraphAuthoring.Output Body(string name, MatrixGraphAuthoring.Output parent, double spin, double size)
        {
            var body = graph.Node("Transform", $"{name} body", ("scale", "vector3", new[] { size, size, size }));
            graph.Connect(parent, body, "parent");
            if (spin != 0) graph.Connect(Spin($"{name} spin", spin), body, "rotation");
            return body;
        }

        // Rotation (degrees) about Z = time × degrees per second.
        MatrixGraphAuthoring.Output Spin(string name, double radiansPerSecond)
        {
            var degrees = graph.Scale(time, DegreesPerSecond(radiansPerSecond), $"{name} (degrees)");
            var rotation = graph.Node("ComposeVector3", $"{name} rotation (Z)");
            graph.Connect(degrees, rotation, "z");
            return rotation;
        }

        void Draw(string name, MatrixGraphAuthoring.Output matrix, double[] color, string asset) =>
            graph.DrawModel($"{name} mesh", matrix, asset, color);
    }
}
