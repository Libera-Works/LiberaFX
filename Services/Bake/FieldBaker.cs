using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Bake;

/// <summary>
/// #110: bakes a Simulation Field into an LFBK Field Sequence. The effect runs headless from time 0 at fixed steps
/// (the time and determinism contract), the field's velocity grid is read after every step, and the result plays back
/// through the same field with solver Baked (docs/design/bake.md).
/// </summary>
public static class FieldBaker
{
    public const int DefaultFramesPerSecond = 30;
    public const int StepsPerSecond = 60;

    public sealed record Settings(string FieldName, double Seconds, int FramesPerSecond = DefaultFramesPerSecond, bool Loop = false);

    /// <summary>The bake settings saved on a Simulation Field node (Bake Seconds, Bake Frames per Second, Bake Loops).</summary>
    public static Settings SettingsFrom(GraphNodeSnapshot node) => new(
        Text(node, "fieldName")?.Trim() ?? "",
        Number(node, "bakeSeconds") ?? 4,
        (int)Math.Round(Number(node, "bakeFps") ?? DefaultFramesPerSecond),
        node.Parameters?.FirstOrDefault(item => item.Id == "bakeLoop")?.Value.ValueKind == JsonValueKind.True);

    /// <summary>True when the node holds baked data whose source (graph + settings) no longer matches.</summary>
    public static bool IsStale(GraphSnapshot graph, GraphNodeSnapshot node)
    {
        if (Text(node, "bakedData") is not { Length: > 0 } text) return false;
        try
        {
            var hash = BakeFile.Read(Convert.FromBase64String(text)).Header.SourceHash;
            return !hash.AsSpan().SequenceEqual(BakeFile.SourceHash(SourceDescription(graph, SettingsFrom(node))));
        }
        catch (Exception exception) when (exception is FormatException or InvalidDataException) { return true; }
    }

    /// <summary>Bakes the field and returns the LFBK. The bake always runs the live solver (Play Baked is ignored).</summary>
    public static byte[] Bake(GraphSnapshot graph, Settings settings, string nativeLibrary)
    {
        graph = WithoutBakedData(graph);
        if (!double.IsFinite(settings.Seconds) || settings.Seconds <= 0 || settings.Seconds > 120)
            throw new InvalidDataException("Bake from 0 to 120 seconds.");
        if (settings.FramesPerSecond is < 1 or > StepsPerSecond || StepsPerSecond % settings.FramesPerSecond != 0)
            throw new InvalidDataException("Frames per second must divide 60 (1, 2, 3, 4, 5, 6, 10, 12, 15, 20, 30 or 60).");
        var table = WorldFieldTable.Extract(graph);
        var field = table.Find(settings.FieldName);
        if (field < 0 || table.Fields[field].Kind != WorldFieldKind.Simulation)
            throw new InvalidDataException($"'{settings.FieldName}' is not a Simulation Field of this effect.");
        var frames = (int)Math.Round(settings.Seconds * settings.FramesPerSecond);
        if (frames < 1 || frames > BakeFile.MaxFrames) throw new InvalidDataException($"A bake holds 1 to {BakeFile.MaxFrames} frames.");
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));

        using var native = new Native(nativeLibrary);
        var host = native.Create(package);
        try
        {
            native.Check(native.Advance(host, 0, 0), "start");
            var stride = StepsPerSecond / settings.FramesPerSecond;
            var values = new List<float>();
            int[]? dims = null;
            var cell = 0.0;
            var step = 0;
            for (var frame = 0; frame < frames; frame++)
            {
                var target = frame * stride;
                while (step < target)
                {
                    step++;
                    native.Check(native.Advance(host, step / (double)StepsPerSecond, 1.0 / StepsPerSecond), "step");
                }
                var (frameDims, frameCell, grid) = native.Grid(host, (uint)field);
                if (dims is null) { dims = frameDims; cell = frameCell; }
                else if (!dims.SequenceEqual(frameDims)) throw new InvalidDataException("The field's grid changed size during the bake.");
                values.AddRange(grid);
            }
            var size = dims!.Select(axis => axis * cell).ToArray();
            var header = new BakeFile.Header(BakeFile.BakeKind.FieldSequence, 3, dims, frames,
                frames > 1 ? settings.FramesPerSecond : 0, settings.Loop, [1, 0, 0, 0],
                size.Select(extent => -extent / 2).ToArray(), size, 0,
                BakeFile.SourceHash(SourceDescription(graph, settings)));
            return BakeFile.Write(header, values.ToArray());
        }
        finally { native.Release(host); }
    }

    /// <summary>The canonical source of a bake: the graph and the settings (for the staleness check).</summary>
    public static string SourceDescription(GraphSnapshot graph, Settings settings) =>
        JsonSerializer.Serialize(new { graph = WithoutBakedData(graph), settings = settings with { FieldName = settings.FieldName.Trim() } });

    /// <summary>The Simulation Field node with this name in the graph's World Field graph, or null.</summary>
    public static GraphNodeSnapshot? FindFieldNode(GraphSnapshot graph, string fieldName)
    {
        if (GraphLayers.Find(graph, GraphLayer.Field) is not { } container || container.ChildGraph is null) return null;
        return container.ChildGraph.Nodes.FirstOrDefault(node => node.Kind.Value == WorldFieldTable.SimulationKind &&
            node.Parameters?.FirstOrDefault(item => item.Id == "fieldName")?.Value is { ValueKind: JsonValueKind.String } name &&
            name.GetString()?.Trim() == fieldName);
    }

    /// <summary>The parameters that store <paramref name="baked"/> on a Simulation Field and turn Play Baked on
    /// (null: remove the baked data and play live).</summary>
    public static IReadOnlyList<NodeParameterSnapshot> BakedParameters(GraphNodeSnapshot node, byte[]? baked)
    {
        var parameters = (node.Parameters ?? []).Where(item => item.Id is not ("playBaked" or "bakedData")).ToList();
        parameters.Add(new NodeParameterSnapshot("playBaked", "bool", JsonSerializer.SerializeToElement(baked is not null)));
        parameters.Add(new NodeParameterSnapshot("bakedData", NodeParameter.BakedDataType,
            JsonSerializer.SerializeToElement(baked is null ? "" : Convert.ToBase64String(baked))));
        return parameters;
    }

    // The source of a bake leaves out what a bake writes (the data and the Play Baked switch) and the bake settings
    // (the description carries them once, as Settings, so a default and an explicit value hash the same).
    private static GraphSnapshot WithoutBakedData(GraphSnapshot graph) => graph with
    {
        Nodes = graph.Nodes.Select(node => node with
        {
            Parameters = node.Parameters?.Where(item => item.Id is not ("bakedData" or "playBaked" or "bakeSeconds" or "bakeFps" or "bakeLoop")).ToArray(),
            ChildGraph = node.ChildGraph is { } child ? WithoutBakedData(child) : null
        }).ToArray()
    };

    private static string? Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;
    private static double? Number(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : null;

    private sealed class Native : IDisposable
    {
        private readonly IntPtr _library;
        public Native(string path) => _library = NativeLibrary.Load(path);
        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));

        public ulong Create(byte[] package)
        {
            Check(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 256UL * 1024 * 1024, 4096, 10000, out var host), "create");
            return host;
        }
        public int Advance(ulong host, double time, double delta) => Export<AdvanceHost>("libera_spawnable_host_advance")(host, time, delta);
        public void Release(ulong host) => Export<ReleaseHost>("libera_spawnable_host_release")(host);
        public (int[] Dims, double Cell, float[] Values) Grid(ulong host, uint field)
        {
            var read = Export<ReadGrid>("libera_spawnable_host_world_field_grid");
            var dims = new uint[3];
            var status = read(host, field, dims, out var cell, null, 0, out var count);
            if (status == 7 /* NotReady */)
                throw new InvalidDataException("The field was never stepped: nothing in the effect reads it. Let a particle system read it while baking.");
            Check(status, "grid");
            var values = new float[count];
            Check(read(host, field, dims, out cell, values, count, out count), "grid");
            return (dims.Select(axis => (int)axis).ToArray(), cell, values);
        }
        public void Check(int status, string step)
        {
            if (status != 0) throw new InvalidDataException($"Baking failed at {step} (native result {status}).");
        }
        public void Dispose() => NativeLibrary.Free(_library);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdvanceHost(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReleaseHost(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReadGrid(ulong host, uint field, uint[] dims, out double cell, float[]? values, ulong capacity, out ulong count);
    }
}
