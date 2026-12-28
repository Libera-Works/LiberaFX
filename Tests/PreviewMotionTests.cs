using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Timeline;

// #179 the preview motion: the owner offset the preview sends for each motion kind (orbit, drag by hand on the
// motion pad, path through points), saved in the .lfxproj, undoable, readable and settable over MCP.
internal static class PreviewMotionTests
{
    public static void Run()
    {
        Offsets();
        Instances();
        Playback();
        Persistence();
        if (Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_UI_PROOF") is { Length: > 0 }) Picture();
        Pad();
        PreviewMotionGraphTests.Run();
        Console.WriteLine("Preview motion (orbit, drag by hand, path; saved in the project) passed.");
    }

    private static void Offsets()
    {
        Require(PreviewMotionEvaluator.Offset(null, 3, new PreviewPoint(5, 5, 5)).SequenceEqual(new double[] { 0, 0, 0 }),
            "Stationary stays at the origin.");
        var circle = new PreviewMotion { Kind = PreviewMotionKind.Circle, Radius = 2, Speed = Math.PI / 2 };
        var quarter = PreviewMotionEvaluator.Offset(circle, 1, null);
        // The runtime calculates in 32-bit floats, with the fast sine: about 1e-6 of the radius off.
        Require(Near(quarter[0], 0, 2e-6) && Near(quarter[1], 0, 1e-6) && Near(quarter[2], 2, 2e-6), $"A circle turns speed × time radians ({string.Join(", ", quarter)}).");
        var drag = new PreviewMotion { Kind = PreviewMotionKind.Drag };
        Require(PreviewMotionEvaluator.Offset(drag, 7, new PreviewPoint(1, 2, 3)).SequenceEqual(new double[] { 1, 2, 3 }) &&
                PreviewMotionEvaluator.Offset(drag, 7, null).SequenceEqual(new double[] { 0, 0, 0 }),
            "Drag follows the pad, ignoring time.");

        // A straight two-point path: 4 m long; ping-pong goes there and back, loop closes the path (8 m round trip).
        var line = new PreviewMotion
        {
            Kind = PreviewMotionKind.Path, PathPoints = [new(0, 0, 0), new(4, 0, 0)], PathSpeed = 2, PathEnd = PreviewPathEnd.PingPong
        };
        Require(Near(PreviewMotionEvaluator.PathLength(line), 4, 1e-6), "The path length is measured along the curve.");
        Require(Near(PreviewMotionEvaluator.Offset(line, 1, null)[0], 2, 1e-3) &&
                Near(PreviewMotionEvaluator.Offset(line, 2, null)[0], 4, 1e-3) &&
                Near(PreviewMotionEvaluator.Offset(line, 3, null)[0], 2, 1e-3) &&
                Near(PreviewMotionEvaluator.Offset(line, 4, null)[0], 0, 1e-3),
            "Ping-pong goes to the last point and back at the path speed.");
        var square = new PreviewMotion
        {
            Kind = PreviewMotionKind.Path, PathPoints = [new(0, 0, 0), new(4, 0, 0), new(4, 0, 4), new(0, 0, 4)], PathSpeed = 3
        };
        var length = PreviewMotionEvaluator.PathLength(square);
        var start = PreviewMotionEvaluator.Offset(square, 0, null);
        var lap = PreviewMotionEvaluator.Offset(square, length / 3, null);
        Require(length > 12 && Near(start[0], 0) && Near(start[2], 0) && Near(lap[0], 0, 1e-6) && Near(lap[2], 0, 1e-6),
            $"A loop closes the path and comes back to the first point after one lap ({length:0.###} m).");
        // A loop has no jump: consecutive frames stay close (Spawn per Unit Distance sees a smooth motion).
        var largest = 0.0;
        var previous = PreviewMotionEvaluator.Offset(square, 0, null);
        for (var frame = 1; frame <= 600; frame++)
        {
            var next = PreviewMotionEvaluator.Offset(square, frame / 60.0, null);
            largest = Math.Max(largest, Distance(previous, next));
            previous = next;
        }
        Require(largest < 3.0 / 60 * 1.05, $"Path motion moves about speed / fps per frame, never jumps ({largest:0.####} m).");
        var far = new PreviewMotion { Kind = PreviewMotionKind.Path, PathPoints = [new(-1000, 0, 0), new(1000, 0, 0), new(1000, 0, 1000)], PathSpeed = 1000 };
        Require(Enumerable.Range(0, 200).All(step => PreviewMotionEvaluator.Offset(far, step * .05, null).All(lane => Math.Abs(lane) <= 1000)),
            "Offsets stay within the ±1000 m the engines accept.");
    }

    private static void Instances()
    {
        var single = PreviewMotionEvaluator.Instances(new PreviewMotion { Kind = PreviewMotionKind.Drag }, 0, 0, new PreviewPoint(1, 2, 3));
        Require(single.Length == 1 && single[0].SequenceEqual(new double[] { 1, 0, 0, 1, 0, 1, 0, 2, 0, 0, 1, 3, 0, 0, 0, 1 }),
            "One instance: a translation matrix (row-major, column vectors).");

        var scatter = new PreviewMotion { Kind = PreviewMotionKind.Scatter, ScatterCount = 8, ScatterSize = new(3, 0.5, 2), ScatterRandomYaw = true, ScatterSeed = 7 };
        var first = PreviewMotionEvaluator.Instances(scatter, 0.3, 0, null);
        var again = PreviewMotionEvaluator.Instances(scatter, 1.7, 0, null);
        var next = PreviewMotionEvaluator.Instances(scatter, 0.3, 1, null);
        Require(first.Length == 8 && first.All(m => Math.Abs(m[3]) <= 3 && Math.Abs(m[7]) <= 0.5 && Math.Abs(m[11]) <= 2),
            "Scatter places every copy inside the box.");
        Require(first.Zip(again).All(pair => pair.First.SequenceEqual(pair.Second)), "Within a loop the places stay put.");
        Require(first.Zip(next).Any(pair => !pair.First.SequenceEqual(pair.Second)), "The next loop draws new places.");
        Require(first.Select(m => m[3]).Distinct().Count() == 8, "Every copy has its own place.");
        Require(first.All(m => Near(m[0] * m[0] + m[8] * m[8], 1, 1e-6) && Near(m[5], 1, 1e-6) && Near(m[0], m[10], 1e-6) && Near(m[2], -m[8], 1e-6)),
            "A random yaw is a turn around Y.");
        Require(PreviewMotionEvaluator.Instances(scatter with { ScatterSeed = 8 }, 0, 0, null)[0][3] != first[0][3], "The seed changes the places.");
        Require(PreviewMotionEvaluator.Instances(scatter with { ScatterRandomYaw = false }, 0, 0, null).All(m => m[0] == 1 && m[10] == 1),
            "Without a random yaw every copy faces forward.");

        var path = new PreviewMotion { Kind = PreviewMotionKind.Path, PathPoints = [new(0, 0, 0), new(10, 0, 0)], PathSpeed = 1, PathEnd = PreviewPathEnd.PingPong, PathOrient = true };
        var going = PreviewMotionEvaluator.Instances(path, 2, 0, null)[0];
        var coming = PreviewMotionEvaluator.Instances(path, 15, 0, null)[0];
        Require(Near(going[2], 1, 1e-6) && Near(going[10], 0, 1e-6) && Near(going[3], 2, 1e-3) && Near(coming[2], -1, 1e-6),
            "Face along the path turns forward (+Z) to the way the owner travels.");
        Require(PreviewMotionEvaluator.Instances(path with { PathOrient = false }, 2, 0, null)[0][10] == 1, "Without it the owner keeps facing forward.");

        // The control the engines receive: 16 numbers per instance, refused when malformed.
        var matrices = first.SelectMany(m => m).ToArray();
        LiberaFx.Services.Preview.CompiledPreviewProtocol.CreateControl(System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(new { type = "preview_motion", matrices }));
        Require(Throws(() => LiberaFx.Services.Preview.CompiledPreviewProtocol.CreateControl(System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(
                    new { type = "preview_motion", matrices = matrices.Take(15).ToArray() }))) &&
                Throws(() => LiberaFx.Services.Preview.CompiledPreviewProtocol.CreateControl(System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(
                    new { type = "preview_motion", matrices = new double[] { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1 } }))) &&
                Throws(() => LiberaFx.Services.Preview.CompiledPreviewProtocol.CreateControl(System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(
                    new { type = "preview_motion", offset = new double[] { 1, 2, 3 } }))),
            "A short, non-affine or old offset control is refused.");
        var most = Enumerable.Repeat(single[0], 64).SelectMany(m => m).ToArray();
        LiberaFx.Services.Preview.CompiledPreviewProtocol.CreateControl(System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(new { type = "preview_motion", matrices = most }));
    }

    private static void Playback()
    {
        using var playback = new EditorPlayback();
        var raised = new List<PreviewMotion?>();
        var states = 0;
        playback.UserMotionChanged += (_, motion) => raised.Add(motion);
        playback.StateChanged += (_, _) => states++;
        Require(playback.Motion == 0 && !playback.ShowMotionPad, "A new playback is Stationary.");
        playback.Motion = (int)PreviewMotionKind.Drag;
        Require(raised.Count == 1 && raised[0]?.Kind == PreviewMotionKind.Drag && playback.ShowMotionPad && playback.IsDragMotion,
            "Choosing Drag is reported for the document and shows the pad.");
        playback.Motion = (int)PreviewMotionKind.Scatter;
        playback.ScatterCountText = "12";
        playback.ScatterSizeText = "4, 0, 1";
        playback.ScatterRandomYaw = true;
        Require(playback.IsScatterMotion && playback.MotionSettings.ScatterCount == 12 && playback.MotionSettings.ScatterSize == new PreviewPoint(4, 0, 1) &&
                EditorPlayback.PreviewInstances(playback.Snapshot).Length == 12, "Scatter settings play that many copies.");
        playback.ScatterCountText = "65";
        playback.ScatterSizeText = "-1, 0, 0";
        Require(playback.MotionSettings.ScatterCount == 12 && playback.MotionSettings.ScatterSize == new PreviewPoint(4, 0, 1),
            "More than 64 copies or a negative box are refused.");
        playback.Motion = (int)PreviewMotionKind.Drag;
        Require(raised.Count == 6, "Every scatter change is reported for the document.");
        raised.RemoveRange(1, raised.Count - 1);
        var before = states;
        playback.DragTo(new PreviewPoint(1.5, 0, -2));
        Require(states > before && raised.Count == 1 && playback.Snapshot.DragPosition == new PreviewPoint(1.5, 0, -2) &&
                EditorPlayback.PreviewOffset(playback.Snapshot).SequenceEqual(new double[] { 1.5, 0, -2 }),
            "Dragging moves the owner live (a new state goes to the engines) without a document edit.");
        playback.EndDrag();
        Require(playback.DragPosition == new PreviewPoint(1.5, 0, -2), "Stay keeps the owner where it was let go.");
        playback.DragRelease = (int)PreviewDragRelease.Return;
        playback.DragTo(new PreviewPoint(3, 0, 0));
        playback.EndDrag();
        Require(playback.DragPosition is null && EditorPlayback.PreviewOffset(playback.Snapshot).All(lane => lane == 0),
            "Return takes the owner back to the origin when the drag ends.");
        playback.DragHeightText = "1.25";
        Require(playback.DragPosition == new PreviewPoint(0, 1.25, 0) && !playback.IsDragging, "The height box sets Y.");

        playback.Motion = (int)PreviewMotionKind.Path;
        playback.DragTo(new PreviewPoint(2, 0, 0));
        playback.EndDrag();
        playback.AddPathPointCommand.Execute(null);
        playback.PathPointsText = "0, 0, 0\n2, 0, 0\n2 0 2";
        Require(playback.MotionSettings.PathPoints.Count == 3 && playback.MotionSettings.PathPoints[2] == new PreviewPoint(2, 0, 2),
            "Points are typed one per line.");
        var points = playback.MotionSettings.PathPoints;
        playback.PathPointsText = "1, 2";
        Require(playback.MotionSettings.PathPoints.SequenceEqual(points), "A malformed point list is refused.");
        playback.ClearPathCommand.Execute(null);
        Require(playback.MotionSettings.PathPoints.Count == 0, "Clear removes the points.");
        playback.MotionRadiusText = "-1";
        Require(playback.MotionSettings.Radius == 2, "A negative radius is refused.");

        var count = raised.Count;
        playback.ApplyDocumentMotion(new PreviewMotion { Kind = PreviewMotionKind.Circle, Radius = 3 });
        Require(raised.Count == count && playback.IsOrbitMotion && playback.MotionRadiusText == 3.ToString("0.0"),
            "A document motion applies without reporting a user edit.");
        playback.ApplyDocumentMotion(null);
        Require(playback.Motion == 0, "A document without a motion is Stationary.");
    }

    private static void Persistence()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(GraphDefaults.CreateEffect());
        var before = graph.CreateSnapshot();
        Require(graph.PreviewMotion is null, "A new effect is Stationary.");
        var path = new PreviewMotion
        {
            Kind = PreviewMotionKind.Path, PathPoints = [new(0, 0, 0), new(3, 1, 0)], PathSpeed = 4, PathEnd = PreviewPathEnd.PingPong
        };
        graph.SetRootPreviewMotion(path);
        var after = graph.CreateSnapshot();
        Require(graph.PreviewMotion == path && !GraphSnapshot.ContentEquals(before, after), "The motion is document content.");
        Require(Throws(() => graph.SetRootPreviewMotion(path with { Radius = double.NaN })) &&
                Throws(() => graph.SetRootPreviewMotion(path with { PathPoints = [new(0, 0, 5000)] })) && graph.PreviewMotion == path,
            "Non-finite or out-of-range settings are refused.");
        graph.SetRootPreviewMotion(new PreviewMotion());
        Require(graph.PreviewMotion is null, "The default motion is stored as nothing.");
        graph.History.Undo();
        Require(graph.PreviewMotion == path, "Undo restores the motion.");

        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        var json = System.Text.Encoding.UTF8.GetString(stream.ToArray());
        Require(json.Contains("\"PreviewMotion\"") && json.Contains("\"PingPong\"") && json.Contains("\"FormatVersion\":1"),
            "The motion is saved in the .lfxproj (format version 1).");
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
        Require(loaded.Graph.PreviewMotion == path, "Opening the file restores the motion.");
        var bad = json.Replace("\"PathSpeed\":4", "\"PathSpeed\":-4");
        Require(bad != json && Throws(() => ProjectDocumentReader.LoadAsync(
                new MemoryStream(System.Text.Encoding.UTF8.GetBytes(bad))).GetAwaiter().GetResult()),
            "A file with an invalid motion does not load.");
        Require(PackageBytes(before).SequenceEqual(PackageBytes(after)),
            "The motion never reaches a package.");

        // MCP: set a sphere, then a drag place (live), read it back; one undo step per setting change.
        using var playback = new EditorPlayback();
        string Mcp(string? kind = null, double? radius = null, double[][]? points = null, string? pathEnd = null,
            double? dragX = null, double? dragZ = null)
        {
            var task = LiberaFx.Services.Mcp.PreviewMotionMcpTools.PreviewMotion(new ActiveGraphProvider(graph), playback,
                kind, radius, null, null, points, null, pathEnd, null, null, null, null, null, dragX, null, dragZ);
            Dispatcher.UIThread.RunJobs();
            return task.GetAwaiter().GetResult();
        }
        var sphere = Mcp("sphere", 4);
        Require(sphere.Contains("\"kind\":\"sphere\"") && graph.PreviewMotion?.Kind == PreviewMotionKind.Sphere &&
                graph.PreviewMotion.Radius == 4 && playback.IsOrbitMotion, $"MCP sets a sphere ({sphere}).");
        graph.History.Undo();
        Require(graph.PreviewMotion == path, "An MCP change is one undo step.");
        var dragged = Mcp("drag", dragX: 2, dragZ: -1);
        Require(dragged.Contains("\"kind\":\"drag\"") && dragged.Contains("\"offset\":[2,0,-1]") &&
                playback.DragPosition == new PreviewPoint(2, 0, -1), $"MCP moves the owner by hand ({dragged}).");
        var looped = Mcp("path", points: [[0, 0, 0], [1, 0, 0], [1, 0, 1]], pathEnd: "loop");
        Require(looped.Contains("\"pathEnd\":\"loop\"") && graph.PreviewMotion?.PathPoints.Count == 3, $"MCP sets a path ({looped}).");
        Require(Throws(() => Mcp("spiral")) && Throws(() => Mcp(points: [[1, 2]])) && Throws(() => Mcp(radius: -2)),
            "MCP refuses an unknown kind, a short point or a bad radius.");
    }

    private static byte[] PackageBytes(GraphSnapshot snapshot) =>
        LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(
            LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(snapshot with { AssetId = null }));

    // The motion pad, driven with in-process pointer events (never the OS mouse).
    private static void Pad()
    {
        using var playback = new EditorPlayback();
        playback.ApplyDocumentMotion(new PreviewMotion { Kind = PreviewMotionKind.Drag });
        var pad = new PreviewMotionPad { DataContext = playback, Extent = 5 };
        var window = new Window { Width = 300, Height = 300, Content = pad, Position = new PixelPoint(40, 40), ShowActivated = false };
        window.Show();
        try
        {
            window.UpdateLayout();
            Require(pad.Bounds.Width == 180, $"The pad is laid out ({pad.Bounds}).");
            var origin = pad.ToPad(0, 0);
            var target = pad.ToPad(2.5, -2.5);
            InProcessInput.Drag(pad, window, origin, target);
            var place = playback.DragPosition;
            Require(place is { } p && Near(p.X, 2.5, .05) && Near(p.Z, -2.5, .05) && p.Y == 0 && !playback.IsDragging,
                $"Dragging on the pad moves the owner to that place ({place}).");
            InProcessInput.Drag(pad, window, target, new Point(400, -400));
            Require(playback.DragPosition is { } edge && Near(edge.X, 5) && Near(edge.Z, 5),
                $"A drag past the pad stops at its edge ({playback.DragPosition}).");

            playback.Motion = (int)PreviewMotionKind.Path;
            playback.PathPointsText = "0, 0, 0\n4, 0, 0";
            window.UpdateLayout();
            Require(playback.MotionSettings.PathPoints.Count == 2, "The pad shows the path.");

            var transport = new PlaybackTransport { DataContext = playback, ShowFrameTools = true };
            window.Content = transport;
            window.Width = 1400;
            void Pump() { window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); }
            Pump();
            // The groups of the bar: each has the same height, and the panel of the motion does not move them.
            Rect[] Groups() => [.. ((Panel)transport.Content!).Children.Where(child => child.IsVisible && child.Bounds.Height > 0).Select(child => child.Bounds)];
            var closed = Groups();
            Require(closed.Length == 4 && closed.All(group => Math.Abs(group.Height - closed[1].Height) <= 2 && (group.Y >= closed[1].Bottom || Math.Abs(group.Center.Y - closed[1].Center.Y) <= 1)),
                "The button of the motion is as tall as the tools beside it: " + string.Join("; ", closed));
            var button = transport.FindControl<Avalonia.Controls.Primitives.ToggleButton>("MotionButton")!;
            InProcessInput.Click(button, window);
            Pump();
            Require(Groups().SequenceEqual(closed), "The open panel leaves the bar as it was: " + string.Join("; ", Groups()) + ", before " + string.Join("; ", closed));
            var popup = transport.FindControl<Avalonia.Controls.Primitives.Popup>("MotionPopup")!;
            CardGraphTests.Proof(transport.FindControl<Border>("MotionPanel")!, "motion-panel.png");
            Require(popup is { IsOpen: true, IsLightDismissEnabled: false }, "A click elsewhere, as in the engine, does not close the pad.");
            var shown = transport.FindControl<PreviewMotionPad>("MotionPad");
            var add = transport.FindControl<Button>("AddPathPoint");
            Require(shown is { IsEffectivelyVisible: true } && add is { IsEffectivelyVisible: true },
                "The Preview motion panel shows the pad and Add point for a path.");
            add!.Command!.Execute(null);
            Require(playback.MotionSettings.PathPoints.Count == 3, "Add point adds the pad's place.");
            // What was typed counts when the button closes the panel.
            var points = transport.FindControl<TextBox>("PathPoints")!;
            points.Focus();
            points.Text = "0, 0, 0\n7, 0, 0";
            InProcessInput.Click(button, window);
            Pump();
            Require(!popup.IsOpen && playback.MotionSettings.PathPoints is [_, { X: 7 }], "The button closes the panel, and the last number typed is kept.");
        }
        finally { window.Close(); }
    }

    private static void Picture()
    {
        var localization = LiberaFx.Services.Settings.LocalizationService.Shared;
        var language = localization.SelectedLanguage;
        localization.SelectedLanguage = localization.Languages.Single(item => item.Id == "ja");
        _ = new LiberaFx.Services.Settings.ThemeSettingsService();
        using var playback = new EditorPlayback();
        var bar = new Border { Padding = new(10), Child = new PlaybackTransport { DataContext = playback, ShowFrameTools = true } };
        bar.Bind(Border.BackgroundProperty, bar.GetResourceObservable("EffectSurfaceBrush"));
        var window = new Window { Width = 1700, SizeToContent = SizeToContent.Height, Content = bar, ShowActivated = false };
        window.Show();
        try
        {
            window.UpdateLayout();
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            CardGraphTests.Proof(bar, "playback-bar.png");
        }
        finally
        {
            window.Close();
            localization.SelectedLanguage = language;
        }
    }

    private static double Distance(double[] a, double[] b) =>
        Math.Sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));

    private static bool Near(double a, double b, double tolerance = 1e-9) => Math.Abs(a - b) <= tolerance;

    private static bool Throws(Action action)
    {
        try { action(); return false; }
        catch (Exception ex) when (ex is InvalidDataException or ModelContextProtocol.McpException or InvalidOperationException
            or AggregateException or System.Text.Json.JsonException or ArgumentException) { return true; }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
